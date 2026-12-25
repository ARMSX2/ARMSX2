// HelpView.swift — Practical user guide
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

struct HelpSection: Identifiable {
    let id = UUID()
    let title: String
    let icon: String
    let items: [HelpItem]
}

struct HelpItem: Identifiable {
    let id = UUID()
    let question: String
    let answer: String
}

private enum HelpTopic: Hashable, Identifiable {
    case item(section: Int, item: Int)
    case about

    var id: String {
        switch self {
        case .item(let section, let item):
            return "\(section)-\(item)"
        case .about:
            return "about"
        }
    }
}

private let helpData: [HelpSection] = [
    HelpSection(title: "First Steps", icon: "flag", items: [
        HelpItem(
            question: "What do I need?",
            answer: "A PS2 BIOS and your games. Make both from your own PS2 and your own discs. The app comes without them."
        ),
        HelpItem(
            question: "How do I add the BIOS?",
            answer: "Open the BIOS tab, tap Import BIOS and choose the file you made from your PS2. BIN and ROM files work."
        ),
        HelpItem(
            question: "How do I add games?",
            answer: "Tap + in Games and choose Import Games. ISO, CHD, BIN, IMG, MDF, CSO, ZSO, GZ and ELF files work. Games on a drive or in another folder can stay where they are: add them in Settings > Storage with Add External Game Folder."
        ),
        HelpItem(
            question: "How do I get covers?",
            answer: "Open the … menu in Games and choose Download Missing Covers. For a picture of your own, hold a game and choose Covers."
        ),
        HelpItem(
            question: "What can I do with a game?",
            answer: "Tap it to play. Hold it for its own settings, covers, saves, cheats and texture packs."
        ),
        HelpItem(
            question: "How do I pause or stop?",
            answer: "Tap the menu button at the top right. There you can save, change the disc, speed up, restart or go back to your games."
        ),
    ]),
    HelpSection(title: "Controls", icon: "gamecontroller", items: [
        HelpItem(
            question: "How do I use a controller?",
            answer: "Connect it in the Bluetooth settings of your iPhone or iPad. It works right away and the buttons on the screen disappear. Change its buttons in Settings > Game Controller."
        ),
        HelpItem(
            question: "How do I open the menu with a controller?",
            answer: "Press two buttons together. Settings > Game Controller > Controller Shortcuts shows which ones, also for saving, loading and speeding up."
        ),
        HelpItem(
            question: "How do I change the buttons on the screen?",
            answer: "Move and resize them in the pause menu with Edit Virtual Pad Layout. Choose another look in Settings > Virtual Pad."
        ),
    ]),
    HelpSection(title: "Saves", icon: "memorychip", items: [
        HelpItem(
            question: "What is the difference between a save and a save state?",
            answer: "A save is made in the game itself and goes on a memory card, as on a PS2. A save state keeps the exact moment you are in: pause and choose Save / Load States. Save in the game too, because an app update can make old save states stop working."
        ),
        HelpItem(
            question: "Does the app save by itself?",
            answer: "Yes. Every 10 minutes and when you leave a game, it makes a save state in a slot of its own. Change this in Settings > Emulator."
        ),
        HelpItem(
            question: "How do I keep my saves safe?",
            answer: "Settings > Memory Cards > Back Up All Saves puts your memory cards and save states in one file. Restore Saves brings them back, also on another device."
        ),
        HelpItem(
            question: "Can I use a save from somewhere else?",
            answer: "Yes. Hold the game and choose PS2 Saves to import a save file. A whole memory card goes in with Settings > Memory Cards > Import Card."
        ),
    ]),
    HelpSection(title: "When Something Is Wrong", icon: "exclamationmark.bubble", items: [
        HelpItem(
            question: "My game is slow",
            answer: "Set Internal Resolution to 1x in Settings > Graphics and turn off shaders. Turn off Low Power Mode and let your device cool down. Some games are too heavy for older devices."
        ),
        HelpItem(
            question: "My game does not start or looks wrong",
            answer: "Hold the game, open Per-Game Settings and turn off Fast Boot. If you changed other settings there, use Reset All. Still wrong? Send a report."
        ),
        HelpItem(
            question: "How do I report a problem?",
            answer: "Pause and choose Report a Problem, or go to Settings > Diagnostics and tap the time you played. The app makes a file with the details that you can send."
        ),
    ]),
    HelpSection(title: "Settings", icon: "gearshape", items: [
        HelpItem(
            question: "What does this setting do?",
            answer: "Tap the ⓘ next to it. Looking for one? Type its name in the search field at the top of Settings."
        ),
        HelpItem(
            question: "Cheats and widescreen",
            answer: "Turn them on in Settings > Emulator, then restart the game. Your own cheat files go in through Cheats & Patches: hold the game or open the pause menu."
        ),
        HelpItem(
            question: "Achievements",
            answer: "Make a free account at RetroAchievements and log in under Settings > RetroAchievements. Hardcore Mode turns off cheats and loading save states."
        ),
        HelpItem(
            question: "Texture packs",
            answer: "Settings > Texture Packs downloads packs with sharper pictures for some games. You can also import a pack there."
        ),
        HelpItem(
            question: "Speed and frame rate on the screen",
            answer: "Choose what you want to see in Settings > Overlay (OSD)."
        ),
    ]),
]

struct HelpView: View {
    @State private var settings = SettingsStore.shared
    @State private var copyStatusMessage: String?
    @State private var expandedItemIDs: Set<UUID> = []
#if targetEnvironment(macCatalyst)
    @State private var selectedTopic: HelpTopic? = .item(section: 0, item: 0)
#endif

    static var controllerTargetOrder: [String] {
        helpData.flatMap(\.items).map { targetID($0) }
            + ["settings.help.copy-troubleshooting"]
    }

    private static func targetID(_ item: HelpItem) -> String {
        "settings.help.item.\(item.id.uuidString)"
    }

    private var backgroundConfigured: Bool {
        settings.hasCustomBackground && settings.appearance.backgroundEnabledInSettings
    }

    private var backgroundActive: Bool {
        backgroundConfigured
    }

    var body: some View {
#if targetEnvironment(macCatalyst)
        NavigationSplitView {
            List(selection: $selectedTopic) {
                ForEach(helpData.indices, id: \.self) { sectionIndex in
                    let section = helpData[sectionIndex]
                    Section {
                        ForEach(section.items.indices, id: \.self) { itemIndex in
                            let item = section.items[itemIndex]
                            Text(settings.localized(item.question))
                                .tag(HelpTopic.item(section: sectionIndex, item: itemIndex))
                        }
                    } header: {
                        Label(settings.localized(section.title), systemImage: section.icon)
                    }
                }

                Section {
                    Label(settings.localized("Version"), systemImage: "info.circle")
                        .tag(HelpTopic.about)
                } header: {
                    Text(settings.localized("About"))
                }
            }
            .navigationTitle(settings.localized("Help"))
            .listStyle(.sidebar)
        } detail: {
            helpDetail(for: selectedTopic)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
        .navigationSplitViewStyle(.balanced)
        .containerBackground(backgroundActive ? Color.clear : Color(uiColor: .systemGroupedBackground), for: .navigation)
#else
        SettingsForm(order: Self.controllerTargetOrder) {
            ForEach(helpData) { section in
                SettingsGroup(section.title) {
                    ForEach(section.items) { item in
                        DisclosureGroup(isExpanded: expandedBinding(for: item)) {
                            Text(settings.localized(item.answer))
                                .font(.body)
                                .padding(.vertical, 4)
                        } label: {
                            Text(settings.localized(item.question))
                                .font(.body)
                                .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
                                .contentShape(Rectangle())
                                .controllerAccessibilityActionTarget(
                                    label: settings.localized(item.question)
                                ) {
                                    toggle(item)
                                }
                        }
#if ARMSX2_PS2_MODE
                        .ps2Row(Self.targetID(item), settings.localized(item.question)) { [settings] _ in
                            .folder(PS2Folder(.text) { [.line("answer", settings.localized(item.answer))] })
                        }
#endif
                        .settingsRow(Self.targetID(item))
                    }
                }
            }

            SettingsGroup {
                SettingsButton("Copy Troubleshooting Info", id: "settings.help.copy-troubleshooting",
                               icon: "doc.on.doc",
                               info: "Copies the app version, your device and iOS version, to paste into a bug report.",
                               action: copyTroubleshootingInfo)
                if let copyStatusMessage {
                    SettingsNote(copyStatusMessage)
                }
            }
        }
        .navigationTitle(settings.localized("Help"))
        .navigationBarTitleDisplayMode(.inline)
#endif
    }

    private func expandedBinding(for item: HelpItem) -> Binding<Bool> {
        Binding(
            get: { expandedItemIDs.contains(item.id) },
            set: { isExpanded in
                if isExpanded {
                    expandedItemIDs.insert(item.id)
                } else {
                    expandedItemIDs.remove(item.id)
                }
            }
        )
    }

    private func toggle(_ item: HelpItem) {
        if expandedItemIDs.contains(item.id) {
            expandedItemIDs.remove(item.id)
        } else {
            expandedItemIDs.insert(item.id)
        }
    }

    @ViewBuilder
    private func helpDetail(for topic: HelpTopic?) -> some View {
        switch topic {
        case .item(let sectionIndex, let itemIndex):
            let section = helpData[sectionIndex]
            let item = section.items[itemIndex]

            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    Label(settings.localized(section.title), systemImage: section.icon)
                        .font(.headline)
                        .foregroundStyle(.secondary)
                    Text(settings.localized(item.question))
                        .font(.largeTitle)
                        .fontWeight(.bold)
                    Text(settings.localized(item.answer))
                        .font(.body)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .padding(32)
                .frame(maxWidth: .infinity, alignment: .topLeading)
            }
            .navigationTitle(settings.localized(item.question))

        case .about:
            Form {
                Section(settings.localized("App")) {
                    HStack {
                        Text(settings.localized("Version"))
                        Spacer()
                        Text(ARMSX2Bridge.buildVersion())
                            .foregroundStyle(.secondary)
                            .font(.caption)
                    }
                    Button {
                        copyTroubleshootingInfo()
                    } label: {
                        Label(settings.localized("Copy Troubleshooting Info"), systemImage: "doc.on.doc")
                    }
                    if let copyStatusMessage {
                        Text(settings.localized(copyStatusMessage))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }
            }
            .navigationTitle(settings.localized("About"))

        case .none:
            VStack(spacing: 12) {
                Image(systemName: "questionmark.circle")
                    .font(.system(size: 42))
                    .foregroundStyle(.secondary)
                Text(settings.localized("Select a help topic"))
                    .font(.title2)
                    .fontWeight(.semibold)
                    .foregroundStyle(.secondary)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }

    private func copyTroubleshootingInfo() {
        UIPasteboard.general.string = troubleshootingInfoText()
        copyStatusMessage = "Troubleshooting info copied."
    }

    private func troubleshootingInfoText() -> String {
        let bundle = Bundle.main
        let appName = bundle.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String
            ?? bundle.object(forInfoDictionaryKey: "CFBundleName") as? String
            ?? "ARMSX2 iOS"
        let appVersion = bundle.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "Unknown"
        let buildNumber = bundle.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "Unknown"
        let device = UIDevice.current

        return [
            "App: \(appName)",
            "Version: \(appVersion)",
            "Build: \(buildNumber)",
            "Platform: iOS",
            "iOS Version: \(device.systemVersion)",
            "Device Type: \(device.model)"
        ].joined(separator: "\n")
    }
}
