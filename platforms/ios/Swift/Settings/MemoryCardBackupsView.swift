// MemoryCardBackupsView.swift — the backups of one memory card
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct MemoryCardBackupsView: View {
    let card: String

    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var settings = SettingsStore.shared
    @State private var backups: [ARMSX2MemoryCardBackup] = []
    @State private var cardExists = false
    @State private var isBusy = false

    private var targets: [String] {
        ["memory-card-backups.done"] + (cardExists ? ["memory-card-backups.now"] : []) + backups.map(\.path)
    }

    var body: some View {
        NavigationStack {
            SettingsForm {
                if cardExists {
                    SettingsGroup {
                        SettingsButton("Back Up Now", id: "memory-card-backups.now", icon: "plus.square.on.square") {
                            run(success: "The card is backed up.") { [card] in ARMSX2Bridge.backUpMemoryCard(card) }
                        }
                    }
                }
                SettingsGroup("Restore") {
                    if backups.isEmpty {
                        Text(settings.localized("No backups yet."))
                            .foregroundStyle(.secondary)
                    }
                    ForEach(backups, id: \.path) { backup in
                        SettingsButton(Self.title(backup), id: backup.path, icon: "arrow.counterclockwise",
                                       line: detail(backup)) { confirmRestore(backup) }
                    }
                }
            }
            .navigationTitle(card)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Done")) { dismiss() }
                        .controllerAccessibilityActionTarget(
                            id: "memory-card-backups.done",
                            label: settings.localized("Done"),
                            activationFeedback: .back
                        ) {
                            dismiss()
                        }
                }
            }
        }
        .onAppear(perform: reload)
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "memory-card-backups",
            priority: 720,
            onBack: {
                dismiss()
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            focusTopAlignmentMargin: 20,
            focusBottomAlignmentMargin: 20,
            preferredInitialFocusLabel: cardExists ? "memory-card-backups.now" : backups.first?.path,
            declaredTargetOrder: targets
        )
        .contextMenuPanelTextAppearance(text: .white)
    }

    static func title(_ backup: ARMSX2MemoryCardBackup) -> String {
        backup.takenAt.formatted(date: .abbreviated, time: .shortened)
    }

    private func detail(_ backup: ARMSX2MemoryCardBackup) -> String {
        let size = backup.byteCount.formatted(.byteCount(style: .file))
        let notes = (backup.beforeRestore ? ["Before a restore"] : []) + (backup.isHealthy ? [] : ["Damaged"])
        return (notes.map { settings.localized($0) } + [size]).joined(separator: " · ")
    }

    private func reload() {
        backups = ARMSX2Bridge.memoryCardBackups(forCard: card)
        cardExists = ARMSX2Bridge.availableMemoryCards().contains(card)
    }

    private func confirmRestore(_ backup: ARMSX2MemoryCardBackup) {
        let path = backup.path
        let isInSlot = [1, 2].contains { ARMSX2Bridge.memoryCardName(forSlot: $0) == card }
        let success = isInSlot ? "Memory card restored." : "Memory card restored. To use it, choose it in Slot 1 or Slot 2."
        ControllerPrompt.shared.ask(
            settings.localized("Restore This Backup?"),
            message: String(format: settings.localized("“%1$@” goes back to how it was on %2$@, so newer saves are gone from it. The card as it is now is added to this list first."),
                            card, Self.title(backup)),
            actions: [
                .cancel,
                .init(title: settings.localized("Restore"), isDestructive: true) {
                    run(success: success) { [card] in ARMSX2Bridge.restoreMemoryCardBackup(path, of: card) }
                },
            ]
        )
    }

    /// `work` returns what went wrong. It reads and writes the whole card.
    private func run(success: String, _ work: @escaping @Sendable () -> String?) {
        guard !isBusy else { return }
        isBusy = true
        Task {
            let problem = await Task.detached(priority: .userInitiated) { work() }.value
            isBusy = false
            reload()
            ControllerPrompt.shared.ask(
                settings.localized("Backups"), message: settings.localized(problem ?? success), actions: [.ok]
            )
        }
    }
}
