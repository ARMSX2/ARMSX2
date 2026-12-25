// PS2CardPages.swift — a memory card's saves, and a save's Copy, Delete and Information
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// The Browser's pages inside a memory card. A card is read off the main thread as it opens, and again
/// after each change.
@MainActor
enum PS2CardPages {
    private final class Contents {
        var saves: [PS2MemoryCard.Listing]?
        var freeKB: Int?
        var isFormatted = true
        var read: @MainActor () -> Void = {}
    }

    static func folder(_ slot: Int, _ file: URL, _ controller: PS2Controller, _ art: PS2Covers) -> PS2Folder {
        let contents = Contents()
        let folder = PS2Folder(.grid) { [weak controller] in
            guard let controller else { return [] }
            guard let saves = contents.saves else { return [.line("card.reading", ps2Text("Reading the memory card"))] }
            guard contents.isFormatted, !saves.isEmpty else { return [.line("card.empty", ps2Text(contents.isFormatted ? "There is no data." : "Unformatted"))] }
            return saves.map { save($0, slot, file, controller, art, folderChanged: contents.read) }
        }
        let read: @MainActor () -> Void = { [weak contents, weak folder, weak controller] in
            art.cardsChanged(PS2Menus.cards().map(\.file))
            Task {
                let found = await Task.detached(priority: .userInitiated) {
                    (PS2MemoryCard.isFormatted(file), PS2MemoryCard.saves(file), PS2MemoryCard(file)?.freeKB)
                }.value
                guard let contents, let folder, let controller else { return }
                (contents.isFormatted, contents.saves, contents.freeKB) = found
                folder.footnote = !found.0 ? ps2Text("Unformatted") : found.2.map { ps2Text("%@ KB Free", $0.formatted()) }
                controller.reload()
                guard !found.0, controller.cardTask == nil, controller.levels.last?.node.key == "card\(slot)" else { return }
                // A card with no file system is asked about at once, as the BIOS does.
                controller.cardTask = PS2CardTask(.format, controller: controller, card: (slot, file), folder: nil, target: nil) { result in
                    if result == .ok { contents.read() } else if result == nil { _ = controller.back() }
                }
            }
        }
        contents.read = read
        folder.onOpen = read
        return folder
    }

    private static func save(_ listing: PS2MemoryCard.Listing, _ slot: Int, _ file: URL, _ controller: PS2Controller, _ art: PS2Covers,
                             folderChanged: @escaping @MainActor () -> Void) -> PS2Node {
        let key = "save:\(slot)/\(listing.folder)"
        let other = PS2Menus.cards().first { $0.slot != slot && $0.file != file }
        let information = PS2Option(title: ps2Text("Information"), direct: true) { [weak controller] in
            controller?.push(page(listing, slot, file, art))
        }
        func start(_ kind: PS2CardTask.Kind, target: (slot: Int, file: URL)? = nil) {
            controller.cardTask = PS2CardTask(kind, controller: controller, card: (slot, file), folder: listing.folder, target: target) { result in
                guard result == .ok else { return }
                folderChanged()
                if kind == .delete { controller.close(to: controller.levels.count - 1) }
            }
        }
        let folder = PS2Folder(.detail) {
            var list: [PS2Node] = []
            if let other {
                list.append(PS2Node(key: "\(key)/copy", title: ps2Text("Copy"), kind: .action { start(.copy, target: other) }))
            }
            return list + [PS2Node(key: "\(key)/delete", title: ps2Text("Delete"), kind: .action { start(.delete) })]
        }
        folder.tools = { [information] }
        return PS2Node(key: key, title: listing.title.isEmpty ? listing.folder : listing.title, kind: .folder(folder),
                       value: { PS2Menus.cardName(slot) }, options: [information], art: .save(card: file, folder: listing.folder))
    }

    private static func page(_ listing: PS2MemoryCard.Listing, _ slot: Int, _ file: URL, _ art: PS2Covers) -> PS2Node {
        func row(_ key: String, _ title: String, _ value: @escaping @MainActor () -> String?) -> PS2Node {
            PS2Node(key: key, title: ps2Text(title), kind: .action {}, value: value)
        }
        let info = { art.save(card: file, folder: listing.folder) }
        let folder = PS2Folder(.info) {
            [
                row("info.location", "Location") { PS2Menus.cardName(slot) },
                row("info.type", "File Type") { info().map { ps2Text($0.isPS1 ? "Saved Data (PlayStation®)" : "Saved Data (PlayStation®2)") } },
                row("info.size", "File Size") { info().map { ps2Text("%@ KB", $0.sizeKB.formatted()) } },
                row("info.updated", "Last Updated") { PS2Clock.stamp(listing.modified) },
                row("info.protection", "File Protection") { info().map { ps2Text($0.isProtected ? "Copying Prohibited" : "None") } },
            ]
        }
        return PS2Node(key: "info:\(listing.folder)", title: listing.title, kind: .folder(folder), art: .save(card: file, folder: listing.folder))
    }
}
#endif
