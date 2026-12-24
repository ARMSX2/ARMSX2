// MemoryCardSettingsView.swift — iOS memory card creation and slot assignment
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers
import UIKit

struct MemoryCardSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var availableCards: [String] = []
    @State private var slot1Card = ""
    @State private var slot2Card = ""
    @State private var newCardName = "Mcd003"
    @State private var newCardSizeMB = 8
    @State private var createFolderCard = false
    @State private var resultMessage: String?
    @State private var showResult = false
    @State private var pendingDeleteCard: String?
    @State private var exportFile: ExportFile?
    @State private var backups: [(card: String, line: String)] = []
    @State private var openBackups: ExportableCard?
    @State private var showZipImportPicker = false
    @State private var showRestorePicker = false
    @State private var isBusy = false

    private let cardSizes = [8, 16, 32, 64]
    private let pathLikeCharacters: [Character] = ["/", "\\", ":", "*", "?", "\"", "<", ">", "|"]

    private static func exportID(_ card: String) -> String { "settings.memory-cards.export.\(card)" }
    private static func deleteID(_ card: String) -> String { "settings.memory-cards.delete.\(card)" }
    private static func backupsID(_ card: String) -> String { "settings.memory-cards.backups.\(card)" }

    private var controllerTargetOrder: [String] {
        let cards = availableCards.flatMap { [Self.exportID($0), Self.deleteID($0)] }
            + backups.map { Self.backupsID($0.card) }
        return ["settings.memory-cards.slot1", "settings.memory-cards.slot2", "settings.memory-cards.folder"]
            + (createFolderCard ? [] : ["settings.memory-cards.size"])
            + ["settings.memory-cards.create"]
            + cards
            + ["settings.memory-cards.import", "settings.memory-cards.back-up-all", "settings.memory-cards.restore-all"]
    }

    var body: some View {
        SettingsForm(order: controllerTargetOrder) {
            SettingsGroup("Assigned Cards", note: "Restart the game to apply.") {
                SettingsPicker("Slot 1", id: "settings.memory-cards.slot1",
                               selection: $slot1Card, options: cardPickerOptions)
                    .onChange(of: slot1Card) { _, newValue in
                        ARMSX2Bridge.setMemoryCard(name: newValue, forSlot: 1, enabled: !newValue.isEmpty)
                    }
                SettingsPicker("Slot 2", id: "settings.memory-cards.slot2",
                               selection: $slot2Card, options: cardPickerOptions)
                    .onChange(of: slot2Card) { _, newValue in
                        ARMSX2Bridge.setMemoryCard(name: newValue, forSlot: 2, enabled: !newValue.isEmpty)
                    }
            }

            SettingsGroup("Create Memory Card") {
                TextField(settings.localized("Card name"), text: $newCardName)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()

                SettingsToggle("Folder Memory Card", id: "settings.memory-cards.folder", isOn: $createFolderCard,
                               line: "Handy for one game's saves.",
                               info: "File cards support 8 MB, 16 MB, 32 MB, and 64 MB. Folder cards match the ARMSX2/PCSX2 folder-card behavior and are useful for game-specific saves.")

                if !createFolderCard {
                    SettingsPicker("Size", id: "settings.memory-cards.size", selection: $newCardSizeMB,
                                   options: cardSizes.map { (id: $0, title: "\($0) MB") },
                                   info: "File cards can be larger than the PS2's 8 MB. A few games do not work with a card over 8 MB.")
                }

                SettingsButton(createFolderCard ? "Create Folder Card" : "Create Card",
                               id: "settings.memory-cards.create", icon: "memorychip", action: createCard)
            }

            SettingsGroup("Available Cards") {
                if availableCards.isEmpty {
                    Text(settings.localized("No cards found."))
                        .foregroundStyle(.secondary)
                } else {
                    ForEach(availableCards, id: \.self) { card in
                        HStack {
                            Image(systemName: (slot1Card == card || slot2Card == card) ? "checkmark.circle.fill" : "circle")
                                .foregroundStyle((slot1Card == card || slot2Card == card) ? .green : .secondary)
                            Text(card)
                            Spacer()
                            Button {
                                exportCard(card)
                            } label: {
                                Image(systemName: "square.and.arrow.up")
                            }
                            .buttonStyle(.borderless)
                            .controllerAccessibilityActionTarget(
                                id: Self.exportID(card),
                                label: settings.localized("Export") + " " + card
                            ) {
                                exportCard(card)
                            }
                            Button {
                                pendingDeleteCard = card
                            } label: {
                                Image(systemName: "trash")
                                    .uiCriticalForegroundStyle()
                            }
                            .buttonStyle(.borderless)
                            .controllerAccessibilityActionTarget(
                                id: Self.deleteID(card),
                                label: settings.localized("Delete") + " " + card
                            ) {
                                pendingDeleteCard = card
                            }
                        }
                    }
                }
            }

            if !backups.isEmpty { backupsGroup }

            SettingsGroup("Import") {
                SettingsButton("Import Card from ZIP", id: "settings.memory-cards.import", icon: "doc.zipper",
                               line: "Takes the first .ps2 file in the archive.",
                               info: "Adds a memory card from a ZIP, such as a downloaded save. The first .ps2 file inside is used.") {
                    showZipImportPicker = true
                }
            }

            SettingsGroup("All Saves") {
                SettingsButton("Back Up All Saves", id: "settings.memory-cards.back-up-all", icon: "square.and.arrow.up",
                               info: "Puts all your memory cards and save states in one file. Keep it in iCloud Drive and you can restore it on another device.") {
                    backUpSaves(named: "ARMSX2 Saves " + Date.now.formatted(Date.ISO8601FormatStyle(timeZone: .current).year().month().day()))
                }
                .disabled(isBusy)
                SettingsButton("Restore Saves", id: "settings.memory-cards.restore-all", icon: "square.and.arrow.down",
                               info: "Takes a file from Back Up All Saves, or a folder card you exported.",
                               action: confirmRestore)
                    .disabled(isBusy)
            }
        }
        .navigationTitle(settings.localized("Memory Cards"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear(perform: refresh)
        .controllerPrompt(
            settings.localized("Memory Cards"),
            isPresented: $showResult,
            message: settings.localized(resultMessage ?? ""),
            actions: [.ok]
        )
        .controllerPrompt(
            settings.localized("Delete Memory Card?"),
            isPresented: Binding(
                get: { pendingDeleteCard != nil },
                set: { if !$0 { pendingDeleteCard = nil } }
            ),
            message: pendingDeleteCard.map {
                settings.localized("Delete \"\($0)\"? Saves on it will be lost, and it will be removed from any slot it is assigned to.")
            } ?? "",
            actions: [
                .cancel,
                .init(title: settings.localized("Delete"), isDestructive: true) {
                    if let card = pendingDeleteCard {
                        let success = ARMSX2Bridge.deleteMemoryCard(named: card)
                        refresh()
                        resultMessage = success ? "Memory card deleted." : "Could not delete the memory card. It may be in use."
                        showResult = true
                    }
                },
            ]
        )
        .sheet(item: $exportFile) { file in
            ExportDocumentPicker(file: file)
        }
        .sheet(item: $openBackups, onDismiss: refresh) { MemoryCardBackupsView(card: $0.name) }
        .sheet(isPresented: $showRestorePicker) {
            ImportDocumentPicker(allowedContentTypes: [.zip], allowsMultipleSelection: false, asCopy: false) { result in
                showRestorePicker = false
                if case .success(let urls) = result, let url = urls.first { restoreSaves(from: url) }
            }
        }
        .sheet(isPresented: $showZipImportPicker) {
            ImportDocumentPicker(
                allowedContentTypes: [.zip, UTType("com.pkware.zip-archive"), .archive].compactMap { $0 },
                allowsMultipleSelection: false,
                asCopy: true
            ) { result in
                showZipImportPicker = false
                switch result {
                case .success(let urls):
                    importMemcardZip(urls)
                case .failure(let error):
                    if !FileImportHandler.isUserCancelledPickerError(error) {
                        resultMessage = "Could not import the ZIP archive.\n\(error.localizedDescription)"
                        showResult = true
                    }
                }
            }
        }
    }

    /// A card is only made when a game starts, so a slot can name one that is not in the list yet.
    private var cardPickerOptions: [(id: String, title: String)] {
        let missing = Set([slot1Card, slot2Card]).subtracting(availableCards + [""]).sorted()
        return [(id: "", title: "Unplugged")]
            + (missing + availableCards).map { (id: $0, title: $0) }
    }

    private func refresh() {
        availableCards = ARMSX2Bridge.availableMemoryCards()
        slot1Card = ARMSX2Bridge.memoryCardName(forSlot: 1) ?? ""
        slot2Card = ARMSX2Bridge.memoryCardName(forSlot: 2) ?? ""
        // A deleted card stays listed while it has backups.
        let deleted = ARMSX2Bridge.memoryCardsWithBackups().filter { !availableCards.contains($0) && backupLine($0) != nil }
        backups = (availableCards + deleted).map { (card: $0, line: backupLine($0) ?? "No backups yet.") }
    }

    private func createCard() {
        if let validationMessage = validateNewMemoryCardName(newCardName) {
            resultMessage = validationMessage
            showResult = true
            return
        }

        let success = ARMSX2Bridge.createMemoryCard(named: newCardName, sizeMB: newCardSizeMB, folder: createFolderCard)
        refresh()
        resultMessage = success ? "Memory card created." : "Could not create memory card. Check the name, size, or whether it already exists."
        showResult = true
    }

    private func validateNewMemoryCardName(_ name: String) -> String? {
        let trimmedName = name.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmedName.isEmpty {
            return "Enter a name for the memory card first."
        }

        if trimmedName.contains(where: { pathLikeCharacters.contains($0) }) {
            return "Memory card names cannot contain folder or path characters like / or \\."
        }

        if availableCards.contains(where: { $0.caseInsensitiveCompare(trimmedName) == .orderedSame }) {
            return "A memory card with this name already exists."
        }

        return nil
    }

    private var backupsGroup: some View {
        SettingsGroup("Backups", note: "A card in a slot is copied when a game starts, if it has changed. The newest 3 copies stay, and one from each of 4 earlier days.") {
            ForEach(backups, id: \.card) { card, line in
                SettingsButton(card, id: Self.backupsID(card), icon: "clock.arrow.circlepath", line: line) {
                    openBackups = ExportableCard(name: card)
                }
            }
        }
    }

    /// When the newest backup was made, and the space they all take.
    private func backupLine(_ card: String) -> String? {
        let backups = ARMSX2Bridge.memoryCardBackups(forCard: card)
        guard let newest = backups.first else { return nil }
        let size = backups.reduce(0) { $0 + $1.byteCount }
        return MemoryCardBackupsView.title(newest) + " · " + size.formatted(.byteCount(style: .file))
    }

    private func exportCard(_ name: String) {
        let url = URL(filePath: ARMSX2Bridge.memoryCardDirectory()).appending(path: name)
        guard let isFolder = try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory else { return refresh() }
        if isFolder {
            backUpSaves(named: name, card: name)
        } else {
            exportFile = ExportFile(url: url, isTemporary: false)
        }
    }

    private func backUpSaves(named name: String, card: String? = nil) {
        guard !isBusy else { return }
        isBusy = true
        Task {
            let folder = ImportFileCopier.stagingFolder.appending(path: UUID().uuidString)
            let file = folder.appending(path: name + ".zip")
            let export = ExportFile(url: file, isTemporary: true)
            let (problem, damaged) = await FileImportHandler.shared.withCopyPanel { progress in
                progress.localizedDescription = file.lastPathComponent
                return await Task.detached {
                    try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                    let result = ARMSX2Bridge.writeSaves(toPath: file.path, card: card, freeBytes: ChdConverter.freeBytes(at: folder) ?? .max, progress: progress)
                    return (result.problem, result.damaged)
                }.value
            }
            isBusy = false
            let leftOut = damaged > 0 ? leftOutLine(damaged) : nil
            if let problem {
                show([settings.localized(problem), leftOut].compactMap { $0 }.joined(separator: "\n"))
            } else if FileManager.default.fileExists(atPath: file.path) {
                guard let leftOut else { return exportFile = export }
                ControllerPrompt.shared.ask(settings.localized("Back Up All Saves"), message: leftOut,
                                            actions: [.init(title: settings.localized("OK"), isCancel: true) { exportFile = export }])
            }
        }
    }

    private func leftOutLine(_ count: Int) -> String {
        String(format: settings.localized("Left out because they are empty or damaged: %d."), count)
    }

    private func confirmRestore() {
        guard !ARMSX2Bridge.isVMRunning() else { return show("Close the game first, then try again.") }
        ControllerPrompt.shared.ask(
            settings.localized("Restore Saves"),
            message: settings.localized("A card in the file replaces yours if the name is the same. Yours is added to Backups first. Your save states all stay. If a slot is taken, the one from the file goes to a free slot."),
            actions: [.cancel, .init(title: settings.localized("Restore")) { showRestorePicker = true }]
        )
    }

    private func restoreSaves(from url: URL) {
        isBusy = true
        Task {
            let lines = await FileImportHandler.shared.withCopyPanel { progress in
                let accessing = url.startAccessingSecurityScopedResource()
                defer { if accessing { url.stopAccessingSecurityScopedResource() } }
                do {
                    let (problem, counts) = try await Task.detached {
                        try ImportFileCopier.download(url, progress: progress)
                        let staging = ImportFileCopier.stagingFolder.appending(path: UUID().uuidString)
                        defer { try? FileManager.default.removeItem(at: staging) }
                        try FileManager.default.createDirectory(at: staging, withIntermediateDirectories: true)
                        let restore = ARMSX2Bridge.restoreSaves(fromPath: url.path, staging: staging.path,
                                                                freeBytes: ChdConverter.freeBytes(at: staging) ?? .max, progress: progress)
                        return (restore.problem, [restore.cards, restore.states, restore.damaged, restore.withoutSlot, restore.failed])
                    }.value
                    return [
                        problem.map(settings.localized),
                        counts[0] + counts[1] > 0 || problem == nil && !progress.isCancelled ? String(format: settings.localized("Memory cards restored: %1$d. Save states restored: %2$d. To use a card, choose it in Slot 1 or Slot 2."), counts[0], counts[1]) : nil,
                        counts[2] > 0 ? leftOutLine(counts[2]) : nil,
                        counts[3] > 0 ? String(format: settings.localized("Save states not restored because all slots of their game are full: %d."), counts[3]) : nil,
                        counts[4] > 0 ? String(format: settings.localized("Could not be saved on this device: %d. Try again."), counts[4]) : nil,
                    ].compactMap { $0 }
                } catch {
                    return progress.isCancelled ? [] : [error.localizedDescription]
                }
            }
            isBusy = false
            refresh()
            if !lines.isEmpty { show(lines.joined(separator: "\n")) }
        }
    }

    private func show(_ message: String) {
        resultMessage = message
        showResult = true
    }

    private func importMemcardZip(_ urls: [URL]) {
        guard let url = urls.first else {
            resultMessage = "No archive was selected."
            showResult = true
            return
        }
        let accessing = url.startAccessingSecurityScopedResource()
        let extractedName = ARMSX2Bridge.extractMemoryCardArchive(at: url)
        if accessing { url.stopAccessingSecurityScopedResource() }
        refresh()
        if let extractedName {
            resultMessage = "Imported memory card \"\(extractedName)\" from the archive."
        } else {
            resultMessage = "No .ps2 memory card was found in the archive, or it could not be read."
        }
        showResult = true
    }
}

private struct ExportableCard: Identifiable {
    let name: String
    var id: String { name }
}

/// A temporary file goes with this, also when the export window is swiped away or never opens.
@MainActor
final class ExportFile: Identifiable {
    let url: URL
    var isTemporary: Bool

    init(url: URL, isTemporary: Bool) {
        self.url = url
        self.isTemporary = isTemporary
    }

    deinit {
        if isTemporary { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    }
}

struct ExportDocumentPicker: UIViewControllerRepresentable {
    let file: ExportFile

    func makeCoordinator() -> Coordinator { Coordinator(file: file) }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [file.url], asCopy: !file.isTemporary)
        picker.delegate = context.coordinator
        return picker
    }

    func updateUIViewController(_ uiViewController: UIDocumentPickerViewController, context: Context) {}

    /// Swiped away tells the delegate nothing, and SwiftUI can hold on to the file for long after.
    static func dismantleUIViewController(_ uiViewController: UIDocumentPickerViewController, coordinator: Coordinator) {
        if coordinator.file.isTemporary { try? FileManager.default.removeItem(at: coordinator.file.url) }
    }

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        fileprivate let file: ExportFile

        init(file: ExportFile) { self.file = file }

        /// The file is moved, not copied, so it is the player's from here on.
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            file.isTemporary = false
        }
    }
}
