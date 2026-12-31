// PS2Textures.swift — texture packs in PS2 Mode: their options, the installed ones and the community catalog
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import UIKit
import UniformTypeIdentifiers

/// The packs installed, each with its game and size (Triangle deletes one), and the catalog as covers in
/// the Browser's room. A pack opens as a page: its cover, what it is and who made it, Download, its
/// description and links. The catalog, the downloads and the installed packs are the app's own.
@MainActor
final class PS2Textures {
    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private var catalog = TextureCatalogModel(serial: nil)
    /// The catalog by game, the running one's first, without the hidden packs.
    private var packs: [TextureCatalogPack] = []
    private var installed: [TexturePack] = []
    private var titles: [String: String] = [:]
    private var query = ""

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    // MARK: The lists

    func node() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            var list = [options(), installedPacks()]
            if catalog.failed {
                list.append(.line("textures.failed", ps2Text("Could not reach the texture catalogue. Check your connection and try again."), .dim))
            } else if catalog.packs == nil {
                list.append(.line("textures.loading", ps2Text("Loading catalogue…"), .dim))
            } else {
                list += [covers(onlyMine: true), covers(onlyMine: false)]
            }
            if !catalog.hidden.isEmpty {
                list.append(PS2Node(key: "textures.hidden", title: ps2Text("Show Hidden Packs"), kind: .action { [unowned self] in
                    catalog.showHidden()
                    sortPacks()
                    controller.reload()
                }))
            }
            if catalog.stale {
                list.append(.line("textures.stale", ps2Text("Showing a saved copy of the catalogue. Could not refresh."), .dim))
            }
            return list + [
                Self.link("textures.submit", ps2Text("Contact us on our Discord to submit a pack ↗"), TextureCatalogCard.discord),
                PS2Node.line("textures.credit", "\(ps2Text("Download Texture Packs")). \(ps2Text("Links from the Texture Packs Archive by Sad Origami"))", .dim),
            ]
        }
        folder.onOpen = { [unowned self] in open() }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("Import")) { [unowned self] in askForFile(.open([.zip, UTType(filenameExtension: "zst"), UTType(filenameExtension: "tzst"), .data].compactMap(\.self)) { [unowned self] in take($0) }) },
                PS2Option(title: ps2Text("Import Folder")) { [unowned self] in askForFile(.open([.folder]) { [unowned self] in take($0) }) },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in open() },
                // Texture preloading and dumping are only there.
                PS2SettingsHost.inAppSettings(.texturePacks),
            ]
        }
        return PS2Node(key: "textures", title: ps2Text("Texture Packs"), kind: .folder(folder))
    }

    private func open() {
        // Anew each time: it is made for the game that runs then, and reads the catalog from the app's cache.
        if catalog.active == nil { catalog = TextureCatalogModel(serial: nil) }
        Task { [self, controller] in
            await read()
            await catalog.load()
            sortPacks()
            controller.reload()
        }
    }

    private func sortPacks() {
        let shown = (catalog.packs ?? []).filter { !catalog.hidden.contains($0.id) }
        packs = TextureCatalog.contextFirst(TextureCatalog.sorted(shown, by: .game), context: catalog.context)
    }

    private func read() async {
        let root = TexturePackLibrary.root
        let (found, names) = await Task.detached(priority: .userInitiated) {
            (TexturePackLibrary.installed(in: root), TexturePackLibrary.titlesBySerial())
        }.value
        await catalog.refreshInstalled()
        titles = names
        installed = found.sorted { name($0).localizedStandardCompare(name($1)) == .orderedAscending }
        controller.reload()
    }

    private func name(_ pack: TexturePack) -> String { titles[pack.serial.uppercased()] ?? pack.serial }

    private func options() -> PS2Node {
        let folder = PS2Folder(.rows) {
            [
                PS2Patches.toggle("textures.load", ps2Text("Load Replacement Textures"), \.loadTextureReplacements,
                                  ps2Text("Use installed texture packs.")),
                PS2Patches.toggle("textures.async", ps2Text("Async Loading"), \.loadTextureReplacementsAsync,
                                  ps2Text("Shorter pauses while textures load.")),
                PS2Patches.toggle("textures.precache", ps2Text("Precache Textures"), \.precacheTextureReplacements,
                                  ps2Text("Faster in-game, uses more memory.")),
                .line("textures.restart", ps2Text("Restart the game to apply."), .dim),
            ]
        }
        return PS2Node(key: "textures.options", title: ps2Text("Options"), kind: .folder(folder))
    }

    private func installedPacks() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            guard !installed.isEmpty else { return [.line("textures.none", ps2Text("Nothing here."), .dim)] }
            return installed.map { pack in
                let about = "\(pack.serial)  \(PS2Files.size(Int(pack.bytes)))"
                let delete = PS2Option(title: ps2Text("Delete"), direct: true) { [unowned self] in
                    controller.ask("\(ps2Text("Remove %@", name(pack)))\n\(ps2Text("This cannot be undone."))") { [unowned self] in remove(pack) }
                }
                return PS2Node(key: "textures.pack:\(pack.serial)", title: name(pack), kind: .action {}, value: { about }, options: [delete])
            }
        }
        return PS2Node(key: "textures.installed", title: "\(ps2Text("Installed")) (\(installed.count))", kind: .folder(folder))
    }

    // MARK: The catalog

    private func covers(onlyMine: Bool) -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            let shown = packs.filter { (!onlyMine || catalog.isMine($0)) && TextureCatalog.matches($0, query: query) }
            guard !shown.isEmpty else { return [.line("textures.noMatch", ps2Text("No packs match."))] }
            return shown.map { pack in
                PS2Node(key: "texpack:\(pack.id)", title: pack.gameTitle.isEmpty ? pack.name : pack.gameTitle,
                        kind: .folder(PS2Folder(.text) { [unowned self] in page(pack) }), art: cover(pack))
            }
        }
        folder.tools = { [unowned self] in
            [PS2Option(title: ps2Text("Search packs…"), direct: true) { [unowned self] in
                controller.type(ps2Text("Search packs…"), query) { [unowned self] in query = $0 }
            }]
        }
        return PS2Node(key: onlyMine ? "textures.mine" : "textures.all", title: ps2Text(onlyMine ? "My Games" : "All"), kind: .folder(folder))
    }

    /// Nil while a game runs, when the app loads no covers.
    private func cover(_ pack: TextureCatalogPack) -> PS2Art? {
        guard CoverThumbnailCache.shared.acceptsImages else { return nil }
        let serial = catalog.installSerial(for: pack), title = pack.gameTitle.isEmpty ? pack.name : pack.gameTitle
        return .picture(key: "texcover:\(serial)") {
            await TextureCoverCache.shared.cover(serial: serial, title: title).flatMap { UIImage(contentsOfFile: $0.path) }
        }
    }

    private func page(_ pack: TextureCatalogPack) -> [PS2Node] {
        var list: [PS2Node] = []
        if let cover = cover(pack) { list.append(.picture("texpack.cover", cover)) }
        let game = [pack.gameTitle, "(\(pack.serials.joined(separator: ", ")))"].filter { !$0.isEmpty }
        list.append(.line("texpack.game", game.joined(separator: "  "), .heading))
        var facts = ["\(ps2Text("Creator")): \(pack.creatorText.isEmpty ? ps2Text("Unknown creator") : pack.creatorText)"]
        if let type = pack.type { facts.append("\(ps2Text("Texture Type")): \(Self.typeName(type))") }
        if let status = pack.completeness { facts.append("\(ps2Text("Status")): \(Self.statusName(status))") }
        let files = pack.fileCount.map { "  \(ps2Text("%@ files", $0.formatted()))" } ?? ""
        facts.append("\(ps2Text("Size")): \(TextureCatalog.sizeText(pack.bytes))\(files)")
        list += facts.enumerated().map { PS2Node.line("texpack.fact\($0.offset)", $0.element, .dim) }

        let action = catalog.action(for: pack)
        if action == .installed {
            list.append(.line("texpack.installed", ps2Text("Installed"), .heading))
        } else {
            list.append(PS2Node(key: "texpack.download", title: ps2Text(action == .update ? "Update" : "Download"),
                                kind: .action { [unowned self] in download(pack) }))
        }
        list += PS2Node.paragraphs("texpack.about", pack.description)
        if let source = pack.source { list.append(Self.link("texpack.source", ps2Text("Source ↗"), source)) }
        for (index, creator) in pack.creators.enumerated() {
            if let page = creator.page { list.append(Self.link("texpack.creator\(index)", creator.name, page)) }
#if !ARMSX2_APP_STORE
            if let tip = creator.tip { list.append(Self.link("texpack.tip\(index)", "\(ps2Text("Tip the creator ↗")): \(creator.name)", tip)) }
#endif
            if let socials = creator.socials {
                list.append(Self.link("texpack.socials\(index)", "\(ps2Text("Socials ↗")): \(creator.name)", socials))
            }
        }
        return list + [
            Self.link("texpack.report", ps2Text("Report This Pack"), ReportSheet.contact),
            .line("texpack.reportAbout", ps2Text("Opens armsx2.net/contact. Name the pack and say what is wrong with it."), .dim),
            PS2Node(key: "texpack.hide", title: ps2Text("Hide This Pack"), kind: .action { [unowned self] in
                catalog.hide(pack)
                sortPacks()
                _ = controller.back()
            }),
            .line("texpack.hideAbout", ps2Text("Takes it out of the catalogue on this device. Show Hidden Packs brings it back."), .dim),
        ]
    }

    /// Without the arrow that marks a link in the app, as on Android.
    private static func link(_ key: String, _ title: String, _ url: URL) -> PS2Node {
        PS2Node(key: key, title: title.replacing(" ↗", with: ""), kind: .action { UIApplication.shared.open(url) })
    }

    private static func typeName(_ type: String) -> String {
        switch type {
        case "ai_upscale": ps2Text("AI upscale")
        case "handcrafted": ps2Text("Handcrafted")
        case "mixed": ps2Text("Mixed")
        case "port": ps2Text("Port")
        case "button_replacement": ps2Text("Button replacement")
        default: type
        }
    }

    private static func statusName(_ status: String) -> String {
        switch status {
        case "complete": ps2Text("Complete")
        case "in_progress": ps2Text("In progress")
        case "incomplete": ps2Text("Incomplete")
        case "partial": ps2Text("Partial")
        default: status
        }
    }

    // MARK: Installing and deleting

    private func download(_ pack: TextureCatalogPack) {
        let catalog = catalog
        guard catalog.active == nil else { return }
        catalog.start(pack)
        let bar = controller.startProgress(ps2Text("Download")) { catalog.cancel() }
        Task { [self, controller] in
            var shown = bar
            repeat {
                try? await Task.sleep(for: .milliseconds(100))
                if let progress = catalog.progress {
                    shown.fraction = progress.fractionCompleted
                    let done = Int64(Double(pack.bytes) * progress.fractionCompleted)
                    shown.detail = "\(TextureCatalog.sizeText(done)) / \(TextureCatalog.sizeText(pack.bytes))"
                } else if catalog.active != nil, shown.onCancel != nil {
                    // Unpacking can't be stopped.
                    controller.finish(shown)
                    shown = controller.startProgress(ps2Text("Installing..."))
                }
            } while catalog.active != nil
            controller.finish(shown)
            // What went wrong is told by the catalog, in the app's own prompt.
            guard catalog.finished == pack.id else { return }
            await read()
            controller.tell(ps2Text(catalog.finishedLive ? "Installed. The new textures are on now." : "Installed. It loads when you start the game."),
                            isError: false)
        }
    }

    private func remove(_ pack: TexturePack) {
        Task { [self, controller] in
            let failure = await controller.work(ps2Text("Removing...")) { () -> String? in
                do {
                    try TexturePackLibrary.remove(pack.folder)
                    return nil
                } catch {
                    return error.localizedDescription
                }
            }
            if pack.serial == ARMSX2Bridge.currentTextureSerial() { ARMSX2Bridge.reloadTextureReplacements() }
            await read()
            if let failure { controller.tell("\(ps2Text("Some files could not be removed:"))\n\(failure)") }
        }
    }

    /// A pack's file, or its folder.
    private func take(_ url: URL) {
        let running = ARMSX2Bridge.currentTextureSerial()
        Task { [self, controller] in
            let result = await controller.work(ps2Text("Installing...")) { () -> Result<String, Error> in
                let isScoped = url.startAccessingSecurityScopedResource()
                defer {
                    if isScoped { url.stopAccessingSecurityScopedResource() }
                    ImportFileCopier.discardCopy(url)
                }
                return Result { try ARMSX2Bridge.installTexturePack(at: url, serial: "", fallbackSerial: running) }
            }
            switch result {
            case .success(let serial):
                try? TexturePackLibrary.markImport(in: TexturePackLibrary.root.appendingPathComponent("\(serial)/replacements"))
                // With replacement off a new pack changes nothing on screen and reads as broken.
                SettingsStore.shared.loadTextureReplacements = true
                if serial == running { ARMSX2Bridge.reloadTextureReplacements() }
                await read()
                controller.tell("\(ps2Text("Installed"))\n\(titles[serial.uppercased()] ?? serial)", isError: false)
            case .failure(let error):
                controller.tell(ps2Text(error.localizedDescription))
            }
        }
    }
}
#endif
