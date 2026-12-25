// PS2Files.swift — PS2 Mode's own list of files and folders, before the system's picker
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import UniformTypeIdentifiers

/// Answers a file request with rows a controller can choose from: the system's picker, which takes touch
/// only, and the app's own folder, a folder opening into its folders and then its files. A file is handed
/// over as a copy, as the system's picker does: an import that replaces a file of the same name deletes
/// that one first, and here it could be the very file picked.
@MainActor
final class PS2Files {
    private let controller: PS2Controller
    private let browse: @MainActor (PS2FileRequest) -> Void
    /// The folders opened, read once each as they open.
    private var listed: [URL: [PS2Node]] = [:]

    init(_ controller: PS2Controller, browse: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.browse) = (controller, browse)
    }

    func ask(_ request: PS2FileRequest) {
        let depth = controller.levels.count
        let title = switch request {
        case .open: ps2Text("Import")
        case .game: ps2Text("Launch Game")
        case .save: ps2Text("Export")
        }
        var isSave = false
        if case .save = request { isSave = true }
        let rows = [
            PS2Node(key: "files.browse", title: ps2Text(isSave ? "Save to Files" : "Choose from Files"), kind: .action { [unowned self] in
                controller.close(to: depth)
                if case .open([.folder], _) = request, !AppSignature.opensFolders {
                    controller.choose(AppSignature.warning, [
                        PS2Option(title: ps2Text("Try Anyway")) { [unowned self] in browse(request) },
                        PS2Option(title: ps2Text("Cancel")) {},
                    ], focus: 1)
                } else {
                    browse(request)
                }
            }),
            node(.documentsDirectory, "ARMSX2", request, depth),
        ] + (PS2Media.music.reachable() + PS2Media.videos.reachable()).reduce(into: []) { known, folder in
            // The folders the player gave the CD and DVD players, both lists as one.
            if !known.contains(folder) { known.append(folder) }
        }.map { node($0, $0.lastPathComponent, request, depth) }
        controller.push(PS2Node(key: "files", title: title, kind: .folder(PS2Folder(.rows) { rows })), sound: nil)
    }

    /// The files in `folder` that fit, four folders down at most, no more than 200 and none over 64 MB: it
    /// could be all of a drive.
    nonisolated static func files(in folder: URL, where fits: (URL) -> Bool) -> [URL] {
        let found = FileManager.default.enumerator(at: folder, includingPropertiesForKeys: [.isRegularFileKey, .fileSizeKey], options: .skipsHiddenFiles)
        var files: [URL] = [], seen = 0
        while files.count < 200, seen < 50_000, let found, let next = found.nextObject() as? URL {
            seen += 1
            if found.level > 5 {
                found.skipDescendants()
            } else if fits(next), let facts = try? next.resourceValues(forKeys: [.isRegularFileKey, .fileSizeKey]),
                      facts.isRegularFile == true, facts.fileSize ?? 0 < 64 << 20 {
                files.append(next)
            }
        }
        return files.sorted { $0.path.localizedStandardCompare($1.path) == .orderedAscending }
    }

    /// The line that names what an import left out; nil when that is nothing.
    static func notAdded(_ names: [String]) -> String? {
        guard !names.isEmpty else { return nil }
        let list = names.prefix(5).joined(separator: ", ") + (names.count > 5 ? "… (\(names.count))" : "")
        return ps2Text("Not added: %@", list)
    }

    static func size(_ bytes: Int) -> String {
        Int64(bytes).formatted(.byteCount(style: .binary, spellsOutZero: false).locale(SettingsStore.shared.numberLocale))
    }

    private func node(_ folder: URL, _ title: String, _ request: PS2FileRequest, _ depth: Int) -> PS2Node {
        let rows = PS2Folder(.rows) { [unowned self] in listed[folder] ?? [] }
        rows.onOpen = { [unowned self] in listed[folder] = read(folder, request, depth) }
        return PS2Node(key: folder.path, title: title, kind: .folder(rows))
    }

    private func read(_ folder: URL, _ request: PS2FileRequest, _ depth: Int) -> [PS2Node] {
        let keys: Set<URLResourceKey> = [.isDirectoryKey, .fileSizeKey]
        let found = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: Array(keys), options: .skipsHiddenFiles)
        let items = (found ?? []).map { (url: $0, values: try? $0.resourceValues(forKeys: keys)) }
        func sorted(_ items: [(url: URL, values: URLResourceValues?)]) -> [(url: URL, values: URLResourceValues?)] {
            items.sorted { $0.url.lastPathComponent.localizedStandardCompare($1.url.lastPathComponent) == .orderedAscending }
        }
        let folders = sorted(items.filter { $0.values?.isDirectory == true }).map { node($0.url, $0.url.lastPathComponent, request, depth) }
        switch request {
        case .save(let file):
            return [PS2Node(key: "files.save", title: ps2Text("Save"), kind: .action { [unowned self] in
                controller.close(to: depth)
                save(file, in: folder)
            })] + folders
        case .open([.folder], let done):
            return [PS2Node(key: "files.select", title: ps2Text("Select Folder"), kind: .action { [unowned self] in
                controller.close(to: depth)
                done(folder)
            })] + folders
        case .game(let done):
            let games: Set = ["iso", "chd", "img", "bin", "cue", "mdf", "cso", "zso", "gz", "elf"]
            return folders + sorted(items.filter { $0.values?.isDirectory == false && games.contains($0.url.pathExtension.lowercased()) }).map { item in
                PS2Node(key: item.url.path, title: item.url.lastPathComponent, kind: .action { [unowned self] in
                    controller.close(to: depth)
                    done(item.url)
                }, value: { Self.size(item.values?.fileSize ?? 0) })
            }
        case .open(let types, let done):
            // `.data` is asked for so the system's picker greys nothing out; here it would list every file.
            let named = types.filter { ![.data, .item, .content].contains($0) }
            return folders + sorted(items.filter { item in
                guard item.values?.isDirectory == false else { return false }
                let type = UTType(filenameExtension: item.url.pathExtension.lowercased())
                return named.isEmpty || named.contains { type?.conforms(to: $0) == true }
            }).map { item in
                PS2Node(key: item.url.path, title: item.url.lastPathComponent, kind: .action { [unowned self] in
                    controller.close(to: depth)
                    let folder = FileManager.default.temporaryDirectory.appendingPathComponent("ps2-picked", isDirectory: true)
                    let copy = folder.appendingPathComponent(item.url.lastPathComponent)
                    // The last one picked has been read by now.
                    try? FileManager.default.removeItem(at: folder)
                    do {
                        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                        // A clone on the same volume: at once, whatever its size.
                        try FileManager.default.copyItem(at: item.url, to: copy)
                    } catch {
                        return controller.tell(error.localizedDescription)
                    }
                    done(copy)
                }, value: { Self.size(item.values?.fileSize ?? 0) })
            }
        }
    }

    private func save(_ file: URL, in folder: URL) {
        Task {
            let failure = await controller.work(ps2Text("Save")) { () -> String? in
                let name = file.deletingPathExtension().lastPathComponent, type = file.pathExtension
                var target = folder.appendingPathComponent(file.lastPathComponent), count = 2
                while FileManager.default.fileExists(atPath: target.path) {
                    target = folder.appendingPathComponent("\(name) (\(count))").appendingPathExtension(type)
                    count += 1
                }
                do { try FileManager.default.copyItem(at: file, to: target) } catch { return error.localizedDescription }
                return nil
            }
            controller.tell(failure ?? ps2Text("Saved"), isError: failure != nil)
        }
    }
}
#endif
