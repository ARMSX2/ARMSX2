// PS2SavesView.swift — adds PS2 saves for a game, each on a new memory card
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers

struct PS2SavesView: View {
    let game: ISOEntry

    @State private var settings = SettingsStore.shared
    @State private var isPicking = false
    @State private var isBusy = false
    @State private var showsCards = false
    @State private var newCard: String?
    @State private var problem: String?
#if !ARMSX2_APP_STORE
    @State private var shared: [PS2SharedSave] = []
    private var serial: String { game.metadata[.serial] ?? "" }
#endif

    private var order: [String] {
        var order = ["ps2-saves.import", "ps2-saves.cards"]
#if !ARMSX2_APP_STORE
        order += ["ps2-saves.find"] + shared.map(\.id)
#endif
        return order
    }

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup(note: "Every save gets a new memory card. The cards you have stay as they are.") {
                SettingsButton("Import Save File…", id: "ps2-saves.import", icon: "square.and.arrow.down",
                               info: "Takes PSU and PSV saves and whole PS2 or MC2 cards, also from a ZIP.") { isPicking = true }
                    .disabled(isBusy)
                SettingsButton("Memory Cards", id: "ps2-saves.cards", icon: "memorychip") { showsCards = true }
            }
#if !ARMSX2_APP_STORE
            sharedSaves
#endif
        }
        .navigationTitle(settings.localized("PS2 Saves"))
        .navigationBarTitleDisplayMode(.inline)
        .navigationDestination(isPresented: $showsCards) { MemoryCardSettingsView() }
        .sheet(isPresented: $isPicking) {
            ImportDocumentPicker(allowedContentTypes: [.data], allowsMultipleSelection: false) { result in
                isPicking = false
                guard case .success(let urls) = result, let url = urls.first else { return }
                run { try await add(url, named: url.deletingPathExtension().lastPathComponent) }
            }
        }
        .controllerPrompt(
            settings.localized("Memory Card Added"),
            isPresented: Binding { newCard != nil } set: { if !$0 { newCard = nil } },
            message: String(format: settings.localized("“%@” is ready. Put it in a slot now? The card that is in there is taken out, not deleted."), newCard ?? "")
                + (ARMSX2Bridge.isVMRunning() ? " " + settings.localized("Restart the game to apply.") : ""),
            actions: [
                .init(title: settings.localized("Slot 1")) { insert(slot: 1) },
                .init(title: settings.localized("Slot 2")) { insert(slot: 2) },
                .init(title: settings.localized("Not Now"), isCancel: true),
            ]
        )
        .controllerPrompt(
            settings.localized("PS2 Saves"),
            isPresented: Binding { problem != nil } set: { if !$0 { problem = nil } },
            message: problem ?? "",
            actions: [.ok]
        )
    }

#if !ARMSX2_APP_STORE
    private var sharedSaves: some View {
        SettingsGroup("Saves From Other Players", note: "From the Apollo Save Database.") {
            SettingsButton("Find Saves", id: "ps2-saves.find", icon: "magnifyingglass") {
                run {
                    shared = try await PS2SaveDatabase.saves(serial: serial)
                    if shared.isEmpty { problem = settings.localized("The database has no saves for this game.") }
                }
            }
            .disabled(isBusy || serial.isEmpty)
            ForEach(shared) { save in
                SettingsButton(save.title, id: save.id, icon: "arrow.down.circle", line: save.detail.isEmpty ? nil : save.detail) {
                    run { try await add(PS2SaveDatabase.download(save), named: "\(game.displayName) - \(save.title)") }
                }
                .disabled(isBusy)
            }
        }
    }
#endif

    private func add(_ file: URL, named title: String) async throws {
        newCard = try await Task.detached {
            defer { try? FileManager.default.removeItem(at: file) }
            return try PS2SaveFile.makeCard(from: file, named: title)
        }.value
    }

    private func insert(slot: Int) {
        guard let newCard else { return }
        ARMSX2Bridge.setMemoryCard(name: newCard, forSlot: slot, enabled: true)
    }

    private func run(_ work: @escaping @MainActor () async throws -> Void) {
        isBusy = true
        Task {
            do { try await work() } catch is PS2SaveFile.Failure {
                problem = settings.localized("This file is not a PS2 save the app can read.")
            } catch {
                problem = error.localizedDescription
            }
            isBusy = false
        }
    }
}
