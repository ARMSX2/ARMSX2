// PS2Skins.swift — the skins of the on-screen controller in PS2 Mode: the ones installed and the catalog
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import UIKit
import UniformTypeIdentifiers

/// The skin for every game or for one, the catalog as pictures in the Browser's room, and skins of the
/// player's own. The library, the downloads and the import are the app's.
@MainActor
final class PS2Skins {
    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private let catalog = SkinCatalog(), installer = SkinInstaller()
    private var library: VPadSkinLibraryStore { .shared }
    private var query = ""

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    /// Every game's skin, or the one of the game with `identity`.
    func node(for identity: PadLayoutGameIdentity? = nil) -> PS2Node {
        let layouts = PadLayoutPresetStore.shared
        let active = { @MainActor [library] () -> String? in
            guard let identity else { return library.selectedDescriptor.id }
            return layouts.skinID(for: identity).flatMap { library.descriptor(id: $0)?.id }
        }
        let use = { @MainActor [library] (id: String?) in
            if let identity {
                if let id { layouts.setSkin(id, for: identity, using: library) } else { layouts.clearSkin(for: identity) }
            } else if let id {
                selectVirtualPadSkin(id: id)
            }
        }
        func row(_ key: String, _ title: String, _ id: String?, _ options: [PS2Option] = []) -> PS2Node {
            PS2Node(key: key, title: title, kind: .action { use(id) }, value: { active() == id ? ps2Text("Active") : nil }, options: options)
        }
        let folder = PS2Folder(.rows) { [unowned self] in
            let same = identity == nil ? [] : [row("skin.same", PerGameText.same(library.selectedDescriptor.displayName), nil)]
            return [browse(use)] + same + library.allDescriptors.map { skin in
                row("skin:\(skin.id)", skin.displayName, skin.id,
                    library.importedDescriptors.contains { $0.id == skin.id } ? options(skin) : [])
            }
        }
        folder.tools = { [unowned self] in
            // An archive, a picture, or a folder of pictures.
            let types = ["zip", "skin", "manic", "armsx2skin", "deltaskin", "manicskin"].compactMap { UTType(filenameExtension: $0) }
            return [
                PS2Option(title: ps2Text("Import Skin")) { [unowned self] in
                    askForFile(.open(types + [.image, .data]) { [unowned self] in take($0, use) })
                },
                PS2Option(title: ps2Text("Import Folder")) { [unowned self] in askForFile(.open([.folder]) { [unowned self] in take($0, use) }) },
                PS2SettingsHost.inAppSettings(.skinBrowser),
            ]
        }
        return PS2Node(key: "skins", title: ps2Text(identity == nil ? "Skins" : "Skin"), kind: .folder(folder), value: { [library] in
            active().map { library.descriptor(id: $0)?.displayName ?? $0 } ?? PerGameText.same(library.selectedDescriptor.displayName)
        })
    }

    private func options(_ skin: VPadSkinDescriptor) -> [PS2Option] {
        [
            PS2Option(title: ps2Text("Rename")) { [self] in
                controller.type(ps2Text("Rename Skin"), skin.displayName) { [self] name in
                    attempt { try library.renameImportedSkin(id: skin.id, to: name) }
                }
            },
            PS2Option(title: ps2Text("Delete")) { [self] in
                controller.ask("\(ps2Text("Delete %@?", skin.displayName))\n\(ps2Text("This removes the imported skin. Linked layout presets are kept."))") { [self] in
                    attempt { try library.deleteImportedSkin(id: skin.id) }
                    // It may have been the chosen one.
                    selectVirtualPadSkin(id: library.selectedDescriptor.id)
                }
            },
        ]
    }

    private func attempt(_ work: () throws -> Void) {
        do { try work() } catch { controller.tell(ps2Text(error.localizedDescription)) }
    }

    // MARK: The catalog

    private func browse(_ use: @escaping @MainActor (String?) -> Void) -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            guard !catalog.skins.isEmpty else {
                let state = catalog.lastError ?? (catalog.lastUpdated == nil || catalog.isLoading ? "Loading catalogue…" : "No skins are published yet.")
                return [.line("skins.state", ps2Text(state), .dim)]
            }
            let shown = catalog.skins.filter {
                query.isEmpty || $0.name.localizedStandardContains(query) || $0.author?.localizedStandardContains(query) == true
            }
            guard !shown.isEmpty else { return [.line("skins.noMatch", ps2Text("No skins match that search."))] }
            return shown.map { skin in
                PS2Node(key: "skins.catalog:\(skin.file)", title: skin.name,
                        kind: .folder(PS2Folder(.text) { [unowned self] in page(skin, use) }), art: SkinCatalog.previewURL(for: skin).map { .web($0) })
            }
        }
        folder.onOpen = { [unowned self] in load() }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("Search skins")) { [unowned self] in
                    controller.type(ps2Text("Search skins"), query) { [unowned self] in query = $0 }
                },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in load(force: true) },
            ]
        }
        return PS2Node(key: "skins.browse", title: ps2Text("Browse Skins"), kind: .folder(folder))
    }

    private func load(force: Bool = false) {
        Task { [self, controller] in
            await catalog.fetch(force: force)
            if !controller.isBusy { controller.reload() }
        }
    }

    private func page(_ skin: CatalogSkin, _ use: @escaping @MainActor (String?) -> Void) -> [PS2Node] {
        func action(_ key: String, _ title: String, _ action: @escaping @MainActor () -> Void) -> PS2Node {
            PS2Node(key: "skin.\(key)", title: ps2Text(title), kind: .action(action))
        }
        var list = SkinCatalog.previewURL(for: skin).map { [PS2Node.picture("skin.preview", .web($0))] } ?? []
        list.append(.line("skin.name", skin.name, .heading))
        list.append(.line("skin.author", "\(ps2Text("Creator")): \(skin.author ?? ps2Text("Unknown creator"))", .dim))
        if let size = skin.sizeBytes { list.append(.line("skin.size", "\(ps2Text("Size")): \(PS2Files.size(size))", .dim)) }
        if !skin.isIOSReady { list.append(.line("skin.layout", ps2Text("No recommended layout"), .dim)) }
        guard let installed = library.importedDescriptors.first(where: { $0.catalogID == skin.file }) else {
            return list + [action("get", "Download") { [unowned self] in get(skin, use) }]
        }
        return list + [
            .line("skin.installed", ps2Text("Installed"), .heading),
            action("use", "Use") { [controller] in
                use(installed.id)
                controller.close(to: controller.levels.count - 2)
            },
            action("again", "Reinstall") { [unowned self] in get(skin, nil) },
            action("remove", "Remove") { [unowned self] in
                controller.ask("\(ps2Text("Remove Skin?"))\n\(ps2Text("This deletes the installed skin. Linked layout presets are kept."))") { [unowned self] in
                    installer.uninstall(skin)
                    tell(about: skin)
                }
            },
        ]
    }

    /// A new one is used at once.
    private func get(_ skin: CatalogSkin, _ use: (@MainActor (String?) -> Void)?) {
        Task { [self, controller] in
            let bar = controller.startProgress(ps2Text("Installing..."))
            if use == nil { await installer.reinstall(skin) } else { await installer.install(skin) }
            controller.finish(bar)
            if let use, let new = library.importedDescriptors.first(where: { $0.catalogID == skin.file }) { use(new.id) }
            controller.reload()
            tell(about: skin)
        }
    }

    private func tell(about skin: CatalogSkin) {
        if let error = installer.errors[skin.file] { return controller.tell(ps2Text(error)) }
        if let notice = installer.notices[skin.file] { controller.tell(ps2Text(notice), isError: false) }
    }

    // MARK: Skins of the player's own

    /// Imports a file or everything in a folder, and uses it as Android does.
    private func take(_ url: URL, _ use: @escaping @MainActor (String?) -> Void) {
        Task { [self, controller] in
            let isScoped = url.startAccessingSecurityScopedResource()
            defer { if isScoped { url.stopAccessingSecurityScopedResource() } }
            let inside = url.hasDirectoryPath ? try? FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: nil, options: .skipsHiddenFiles) : nil
            let flow = VPadSkinImportFlow()
            var bar = controller.startProgress(ps2Text("Installing..."))
            let asking = Task { @MainActor in
                // One prompt at most: a pick is one skin.
                while flow.skinReplacePrompt == nil {
                    try await Task.sleep(for: .milliseconds(100))
                }
                guard let prompt = flow.skinReplacePrompt else { return }
                controller.finish(bar)
                @MainActor func answer(_ title: String, _ choice: SkinReplaceChoice) -> PS2Option {
                    PS2Option(title: ps2Text(title)) {
                        if case .cancel = choice {} else { bar = controller.startProgress(ps2Text("Installing...")) }
                        flow.resumeSkinReplace(choice)
                    }
                }
                controller.choose("\(ps2Text("%@ is already installed", prompt.name))\n\(ps2Text("Replace it, or keep both copies?"))", [
                    answer("Replace", .replace(prompt.existingSkinID)), answer("Keep Both", .keepBoth), answer("Cancel", .cancel),
                ], focus: 2)
                // Circle takes the question down with no answer; the import waits for one.
                while controller.dialog != nil { try await Task.sleep(for: .milliseconds(100)) }
                flow.resumeSkinReplace(.cancel)
            }
            let (message, result) = await flow.importCustomSkins(inside ?? [url])
            asking.cancel()
            controller.finish(bar)
            if let result {
                // Without a name of its own a folder's skin is called after its first picture.
                if let first = inside?.first, result.descriptor.displayName == first.deletingPathExtension().lastPathComponent {
                    try? library.renameImportedSkin(id: result.descriptor.id, to: url.lastPathComponent)
                }
                use(result.descriptor.id)
            }
            controller.reload()
            if let message { controller.tell(message, isError: result == nil) }
        }
    }
}
#endif
