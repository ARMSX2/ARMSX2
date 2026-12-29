// TexturePacksView.swift — texture packs and the settings that load them
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

// Downloads, imports and the packs the browser can't remove, or only one game's when serial is set, with options below them.
struct TexturePacksView<Options: View>: View {
    private let serial: String?
    private let options: Options
    // The per-game panel declares its whole controller order, so it reads this page's part from here.
    @Binding private var controllerTargets: [String]
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var settings = SettingsStore.shared
    @State private var packs: [TexturePack]?
    @State private var titles: [String: String] = [:]
    @State private var catalog: TextureCatalogModel
    @State private var browsing: TextureCatalogModel?
    @State private var showPicker = false
    @State private var importing = false

    init(serial: String? = nil, controllerTargets: Binding<[String]> = .constant([]), @ViewBuilder options: () -> Options) {
        self.serial = serial
        self._catalog = State(initialValue: TextureCatalogModel(serial: serial))
        self._controllerTargets = controllerTargets
        self.options = options()
    }

    private var targetPrefix: String { serial == nil ? "settings.textures" : "per-game.textures" }

    var body: some View {
        let running = ARMSX2Bridge.currentTextureSerial()
        page {
            if serial == nil && !running.isEmpty {
                card {
                    LabeledContent(settings.localized("Now Running"), value: running)
                }
            }

            // Buttons and sheets, not links and a toolbar: the wide per-game panel has no navigation stack.
            card("Download Texture Packs") {
                TextureCatalogCard(model: catalog, prefix: targetPrefix) {
                    if catalog.packs != nil { browsing = catalog }
                }
            }

            card(note: "Importing a pack turns replacement textures on for all games.") {
                Button {
                    showPicker = true
                } label: {
                    Label(settings.localized("Import"), systemImage: "square.and.arrow.down")
                }
                .controllerAccessibilityActionTarget(
                    id: "\(targetPrefix).import",
                    label: settings.localized("Import")
                ) {
                    showPicker = true
                }
                .disabled(importing)
            }

            if importing || !listed.isEmpty {
                card {
                    if importing {
                        ProgressView(settings.localized("Installing..."))
                            .frame(maxWidth: .infinity)
                    }
                    ForEach(listed) { pack in
                        row(pack, running: pack.serial == running)
                    }
                }
            }

            options
        }
        .navigationTitle(settings.localized("Texture Packs"))
        .navigationBarTitleDisplayMode(.inline)
        .task {
            await reload()
            await catalog.load()
        }
        .onChange(of: packTargets, initial: true) { _, targets in controllerTargets = targets }
        .sheet(item: $browsing, onDismiss: { Task { await reload() } }) { model in
            TextureBrowserView(model: model, controllerInput: controllerInput)
        }
        .sheet(isPresented: $showPicker) {
            ImportDocumentPicker(
                allowedContentTypes: [.zip, .data],
                allowsMultipleSelection: false,
                asCopy: false
            ) { result in
                showPicker = false
                switch result {
                case .success(let urls):
                    if let url = urls.first {
                        Task { await install(url) }
                    }
                case .failure(let error):
                    if !FileImportHandler.isUserCancelledPickerError(error) {
                        fail(error.localizedDescription)
                    }
                }
            }
        }
    }

    // One game's panel keeps its own look, so only the Settings page gets the dark cards.
    @ViewBuilder
    private func page(@ViewBuilder _ content: @escaping () -> some View) -> some View {
        // Without a declared order, focus would stay on a removed pack's button.
        if serial == nil {
            SettingsForm(order: packTargets + TextureReplacementSettings.order, content: content)
        } else {
            Form(content: content)
                .controllerAccessibilityTargetOrder(packTargets)
        }
    }

    @ViewBuilder
    private func card(
        _ title: String? = nil, note: String? = nil, @ViewBuilder _ content: @escaping () -> some View
    ) -> some View {
        if serial == nil {
            SettingsGroup(title, note: note, content: content)
        } else {
            Section {
                content()
                if let note { PerGameNote(note) }
            } header: {
                if let title { Text(settings.localized(title)) }
            }
        }
    }

    private var packTargets: [String] {
        TextureCatalogCard.targets(prefix: targetPrefix, model: catalog) + (importing ? [] : ["\(targetPrefix).import"])
            + listed.map { "\(targetPrefix).remove.\($0.id)" }
    }

    private func confirmRemoval(_ pack: TexturePack) {
        let title = String(format: settings.localized("Remove %@"), name(pack))
        ControllerPrompt.shared.ask(title, message: settings.localized("This cannot be undone."), actions: [
            .cancel,
            .init(title: settings.localized("Remove"), isDestructive: true) { Task { await remove(pack) } },
        ])
    }

    private func fail(_ message: String) {
        ControllerPrompt.shared.ask(settings.localized("Texture Packs"), message: message, actions: [.ok])
    }

    private func row(_ pack: TexturePack, running: Bool) -> some View {
        HStack(spacing: 12) {
            Image(systemName: running ? "play.circle.fill" : "photo.stack")
                .foregroundStyle(running ? Color.accentColor : .secondary)
                .frame(width: 24)

            VStack(alignment: .leading, spacing: 4) {
                Text(name(pack))
                    .font(.body.weight(.medium))
                Text("\(pack.serial) · \(ByteCountFormatter.string(fromByteCount: pack.bytes, countStyle: .file))")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }

            Spacer()

            Button(role: .destructive) {
                confirmRemoval(pack)
            } label: {
                Image(systemName: "trash")
            }
            .buttonStyle(.borderless)
            .accessibilityLabel(String(format: settings.localized("Remove %@"), name(pack)))
            .controllerAccessibilityActionTarget(
                id: "\(targetPrefix).remove.\(pack.id)",
                label: String(format: settings.localized("Remove %@"), name(pack))
            ) {
                confirmRemoval(pack)
            }
        }
        .padding(.vertical, 4)
    }

    private func name(_ pack: TexturePack) -> String {
        titles[pack.serial.uppercased()] ?? pack.serial
    }

    // The browser uninstalls the packs it has a page for; the rest, imports included, are listed here.
    private var listed: [TexturePack] {
        guard let pages = catalog.packs.map({ Set($0.map(\.id)) }) else {
            return (packs ?? []).filter { $0.catalogIDs.isEmpty || catalog.failed }
        }
        return (packs ?? []).filter { !$0.catalogIDs.contains(where: pages.contains) }
    }

    private func reload() async {
        let root = TexturePackLibrary.root
        let (found, names) = await Task.detached(priority: .utility) {
            (TexturePackLibrary.installed(in: root), TexturePackLibrary.titlesBySerial())
        }.value
        titles = names
        await catalog.refreshInstalled()
        packs = found.filter { pack in serial.map { $0 == pack.serial } ?? true }
            .sorted { name($0).localizedStandardCompare(name($1)) == .orderedAscending }
    }

    private func install(_ url: URL) async {
        importing = true
        let running = ARMSX2Bridge.currentTextureSerial()
        // Read in place: a pack can be gigabytes, and a picker copy would need that space twice.
        let result = await Task.detached(priority: .userInitiated) { () -> Result<String, Error> in
            let scoped = url.startAccessingSecurityScopedResource()
            defer {
                if scoped { url.stopAccessingSecurityScopedResource() }
                ImportFileCopier.discardCopy(url)
            }
            return Result { try ARMSX2Bridge.installTexturePack(at: url, serial: serial ?? "", fallbackSerial: running) }
        }.value
        importing = false
        switch result {
        case .success(let serial):
            try? TexturePackLibrary.markImport(in: TexturePackLibrary.root.appendingPathComponent("\(serial)/replacements"))
            // With replacement off a new pack changes nothing on screen and reads as broken.
            settings.loadTextureReplacements = true
            if serial == running {
                ARMSX2Bridge.reloadTextureReplacements()
            }
        case .failure(let error):
            fail(error.localizedDescription)
        }
        await reload()
    }

    private func remove(_ pack: TexturePack) async {
        do {
            try await Task.detached(priority: .utility) { try TexturePackLibrary.remove(pack.folder) }.value
        } catch {
            fail("\(settings.localized("Some files could not be removed:"))\n\(error.localizedDescription)")
        }
        if pack.serial == ARMSX2Bridge.currentTextureSerial() {
            ARMSX2Bridge.reloadTextureReplacements()
        }
        await reload()
    }
}

struct TextureReplacementSettings: View {
    @State private var settings = SettingsStore.shared

    static let order = [
        "settings.textures.load-replacement-textures",
        "settings.textures.async-loading",
        "settings.textures.precache-textures",
        "settings.textures.preloading",
        "settings.textures.dump-replaceable-textures",
        "settings.textures.dump-mipmaps",
        "settings.textures.dump-during-fmv",
        "settings.textures.dump-direct-textures",
        "settings.textures.dump-palette-textures",
    ]

    var body: some View {
        SettingsGroup("Texture Replacement", note: "Restart the game to apply.") {
            SettingsToggle("Load Replacement Textures", id: "settings.textures.load-replacement-textures",
                           isOn: $settings.loadTextureReplacements, line: "Use installed texture packs.",
                           default: false)
            SettingsToggle("Async Loading", id: "settings.textures.async-loading",
                           isOn: $settings.loadTextureReplacementsAsync, line: "Shorter pauses while textures load.", default: true)
                .disabled(!settings.loadTextureReplacements)
            SettingsToggle("Precache Textures", id: "settings.textures.precache-textures",
                           isOn: $settings.precacheTextureReplacements, line: "Faster in-game, uses more memory.",
                           default: false)
                .disabled(!settings.loadTextureReplacements)
            SettingsPicker("Texture Preloading", id: "settings.textures.preloading",
                           selection: $settings.texturePreloading,
                           options: [(0, "Off"), (1, "Partial"), (2, "Full")],
                           info: "Core texture preloading mode. Full can improve replacement behaviour but may increase memory use.",
                           default: 2)
            if settings.loadTextureReplacements && (settings.precacheTextureReplacements || settings.texturePreloading > 0) {
                SettingsNote("Large texture packs can use a lot of RAM when preload/precache is active and may cause stalls or crashes.", warning: true)
            }
        }

        SettingsGroup("Texture Dumping") {
            SettingsToggle("Dump Replaceable Textures", id: "settings.textures.dump-replaceable-textures",
                           isOn: $settings.dumpReplaceableTextures, line: "For people who make texture packs.",
                           info: "Writes discovered textures to Documents/textures/[Game Serial]/dumps/. This can heavily reduce performance and grow app storage quickly.",
                           default: false)
            if settings.dumpReplaceableTextures {
                SettingsNote("Texture dumping can heavily slow games and create very large dump folders. Turn it off after collecting the textures you need.", warning: true)
            }
            dumpToggle("Dump Mipmaps", id: "settings.textures.dump-mipmaps", \.dumpReplaceableMipmaps, default: false)
            dumpToggle("Dump During FMV", id: "settings.textures.dump-during-fmv", \.dumpTexturesWithFMVActive, default: false)
            dumpToggle("Dump Direct Textures", id: "settings.textures.dump-direct-textures", \.dumpDirectTextures, default: true)
            dumpToggle("Dump Palette Textures", id: "settings.textures.dump-palette-textures", \.dumpPaletteTextures, default: true)
        }
    }

    // Dimmed, not disabled: a disabled row leaves the controller graph and strands focus on the
    // switch above it.
    private func dumpToggle(
        _ title: String,
        id: String,
        _ keyPath: ReferenceWritableKeyPath<SettingsStore, Bool>,
        default defaultValue: Bool
    ) -> some View {
        SettingsToggle(title, id: id, isOn: Binding(
            get: { settings[keyPath: keyPath] },
            set: { newValue in
                guard settings.dumpReplaceableTextures else {
                    ControllerPrompt.shared.ask(
                        settings.localized(title),
                        message: settings.localized("Turn on Dump Replaceable Textures first."), actions: [.ok]
                    )
                    return
                }
                settings[keyPath: keyPath] = newValue
            }
        ), default: defaultValue)
        .opacity(settings.dumpReplaceableTextures ? 1 : 0.5)
    }
}

extension TexturePackLibrary {
    static var root: URL {
        URL.documentsDirectory.appendingPathComponent("textures", isDirectory: true)
    }
}
