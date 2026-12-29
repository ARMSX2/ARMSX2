// PS2BiosManager.swift — PS2 Mode's BIOS files: the one in use, imports, and booting it
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// The BIOS files as rows, each by its file name with its region and version beside it, the one in use
/// marked. Cross uses a BIOS, for the game the list was opened for or for every game; Triangle has the
/// rest and the imports.
@MainActor
final class PS2BiosManager {
    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private var library: BIOSLibraryState { .shared }
    /// The game the list is for, and the BIOS of its own; empty without one.
    private var game: ISOEntry?, own = ""

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    func node(for game: ISOEntry? = nil) -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            // Alone until the files are read, or the cursor would start on Boot BIOS.
            guard library.hasLoaded else { return [.line("bios.loading", ps2Text("Loading…"), .dim)] }
            let files: [PS2Node] = library.entries.isEmpty ? [.line("bios.none", ps2Text("No BIOS Found"), .dim)] : library.entries.map(node)
            return files + (game != nil ? [] : [PS2Node(key: "bios.boot", title: ps2Text("Boot BIOS"), kind: .action { [unowned self] in boot() })])
        }
        folder.onOpen = { [unowned self] in
            self.game = game
            readOwn()
            library.refreshIfNeeded()
        }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("Import BIOS")) { [unowned self] in
                    askForFile(.open(FileImportHandler.biosContentTypes) { [unowned self] in take($0) })
                },
                PS2Option(title: ps2Text("Import Folder")) { [unowned self] in askForFile(.open([.folder]) { [unowned self] in takeFolder($0) }) },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in library.refresh() },
            ]
        }
        return PS2Node(key: "biosfiles", title: ps2Text(game == nil ? "BIOS" : "Per-game BIOS"), kind: .folder(folder))
    }

    private func readOwn() {
        own = game.map { ARMSX2Bridge.getPerGameINIString("Filenames", key: "BIOS", defaultValue: "", forISO: $0.bootName) } ?? ""
    }

    /// A BIOS for the game alone; nil gives it back to the one every game uses.
    private func give(_ game: ISOEntry, _ name: String?) {
        if let name {
            ARMSX2Bridge.setPerGameINIString("Filenames", key: "BIOS", value: name, forISO: game.bootName)
        } else {
            ARMSX2Bridge.deletePerGameINIValue("Filenames", key: "BIOS", forISO: game.bootName)
        }
        readOwn()
        controller.reload()
    }

    private func options(_ bios: BIOSLibraryEntry) -> [PS2Option] {
        var list: [PS2Option] = []
        if let game {
            if bios.valid { list.append(PS2Option(title: ps2Text("Use for every game")) { [unowned self] in library.select(bios) }) }
            if !own.isEmpty { list.append(PS2Option(title: ps2Text("Use global")) { [unowned self] in give(game, nil) }) }
        }
        // Not the one in use.
        if bios.fileName != library.defaultBIOS {
            list.append(PS2Option(title: ps2Text("Delete")) { [unowned self] in
                controller.ask("\(ps2Text("Delete"))\n\(bios.fileName)") { [unowned self] in
                    let file = URL(fileURLWithPath: ARMSX2Bridge.biosDirectory()).appendingPathComponent(bios.fileName)
                    do { try FileManager.default.removeItem(at: file) } catch { return controller.tell(error.localizedDescription) }
                    library.refresh { [controller] _ in controller.reload() }
                }
            })
        }
        return list
    }

    private func node(_ bios: BIOSLibraryEntry) -> PS2Node {
        let about = bios.valid ? bios.descriptionText : ps2Text("Not a boot BIOS")
        return PS2Node(
            key: "bios:\(bios.fileName)", title: bios.fileName,
            kind: .action { [unowned self] in
                guard bios.valid else { return controller.tell(ps2Text("Companion ROM or unsupported BIOS dump")) }
                if let game { give(game, bios.fileName) } else { library.select(bios) }
            },
            value: { [unowned self] in
                if own == bios.fileName { return "\(ps2Text("This game")): \(ps2Text("Active"))" }
                return bios.fileName == library.defaultBIOS ? ps2Text("Active") : about
            },
            details: about, options: options(bios)
        )
    }

    private func boot() {
        let session = GameSession.shared
        guard let running = session.runningGameName else {
            session.bootBIOSOnly()
            return
        }
        guard running != "BIOS" else { return session.returnToGame() }
        controller.ask(session.replaceRunningQuestion(startsWith: nil)) {
            session.shutdownAndBootBIOS()
        }
    }

    // MARK: Imports

    private func take(_ url: URL) {
        let existing = FileImportHandler.shared.existingFileNames(for: [url], preferredDestination: .bios)
        guard !existing.isEmpty else { return add(url, replaces: false) }
        controller.ask("\(ps2Text("Replace existing files?"))\n\(existing.joined(separator: ", "))") { [unowned self] in
            add(url, replaces: true)
        }
    }

    /// Every PS2 BIOS in a folder, with the console's other ROMs that go by its name; one already here is left.
    private func takeFolder(_ folder: URL) {
        Task { [self, controller] in
            let target = URL(fileURLWithPath: ARMSX2Bridge.biosDirectory())
            let done = await controller.work(ps2Text("Import Folder")) { () -> (count: Int, skipped: [String]) in
                let isScoped = folder.startAccessingSecurityScopedResource()
                defer { if isScoped { folder.stopAccessingSecurityScopedResource() } }
                let files = PS2Files.files(in: folder) { ["bin", "rom", "mec", "nvm", "rom1", "rom2", "erom"].contains($0.pathExtension.lowercased()) }
                func stem(_ url: URL) -> String { url.deletingPathExtension().path.lowercased() }
                let found = files.filter { ["bin", "rom"].contains($0.pathExtension.lowercased()) && ARMSX2Bridge.isBIOS(atPath: $0.path) }
                // Another BIOS of the same name stays as it is.
                let here = found.filter { Self.copy($0, into: target) }, stems = Set(here.map(stem))
                for other in files where stems.contains(stem(other)) && !["bin", "rom"].contains(other.pathExtension.lowercased()) {
                    _ = Self.copy(other, into: target)
                }
                return (here.count, found.filter { !here.contains($0) }.map(\.lastPathComponent))
            }
            library.refresh { _ in controller.reload() }
            guard done.count + done.skipped.count > 0 else { return controller.tell(ps2Text("No valid PS2 BIOS files found in that folder.")) }
            controller.tell(["\(ps2Text("Imported")) (\(done.count))", PS2Files.notAdded(done.skipped)].compactMap(\.self).joined(separator: "\n"), isError: done.count == 0)
        }
    }

    /// Whether `file` is in `folder` now, or was already.
    nonisolated static func copy(_ file: URL, into folder: URL) -> Bool {
        let copy = folder.appendingPathComponent(file.lastPathComponent)
        guard FileManager.default.fileExists(atPath: copy.path) else { return (try? FileManager.default.copyItem(at: file, to: copy)) != nil }
        return FileManager.default.contentsEqual(atPath: file.path, andPath: copy.path)
    }

    private func add(_ url: URL, replaces: Bool) {
        Task {
            let importer = FileImportHandler.shared
            await importer.handleURLs([url], preferredDestination: .bios, allowReplacingExistingFiles: replaces)
            // Told in PS2 Mode's own dialog, not the app's.
            importer.showImportAlert = false
            library.refresh { [controller] entries in
                let file = entries.first { $0.fileName == url.lastPathComponent }
                let result = file.map { ps2Text($0.valid ? "Imported" : "Companion ROM or unsupported BIOS dump") } ?? ps2Text("That file could not be added.")
                controller.tell("\(result)\n\(url.lastPathComponent)", isError: file?.valid != true)
                controller.reload()
            }
        }
    }
}
#endif
