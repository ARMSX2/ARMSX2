// PS2Cards.swift — PS2 Mode's memory card manager: every card file, its slot, its backups, new cards and imports
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import UniformTypeIdentifiers

/// A file asked for, or handed over, through the system's file picker over PS2 Mode.
enum PS2FileRequest {
    case open([UTType], done: @MainActor (URL) -> Void)
    /// A game, handed over where it is: far too large to copy.
    case game(done: @MainActor (URL) -> Void)
    case save(URL)
}

/// Every memory card in the Browser's room. Cross opens one: the slot it is in, its backups, export and
/// delete. Triangle offers a new card and the imports.
@MainActor
final class PS2CardManager {
    private struct Card {
        let file: URL
        let isFolder: Bool
        let size: String

        var name: String { file.lastPathComponent }
    }

    private struct Backup: Sendable {
        let path: String, takenAt: Date, bytes: UInt64, isHealthy: Bool, game: String
    }

    private final class Backups { var list: [Backup] = [] }

    private static let autoBackup = Setting<Bool>(section: "MemoryCards", key: "AutoBackup", default: true, codec: .bool)
    private static let sizes = [8, 16, 32, 64]
    private nonisolated static let superblock = "_pcsx2_superblock"

    private let controller: PS2Controller
    private let art: PS2Covers
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private var cards: [Card] = []
    /// The game the list is for, and its own cards by slot.
    private var game: ISOEntry?, own: [Int: String] = [:]

    init(_ controller: PS2Controller, _ art: PS2Covers, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.art, self.askForFile) = (controller, art, askForFile)
    }

    // MARK: The cards

    /// With `game`, the cards it plays with instead of those in the slots.
    func node(for game: ISOEntry? = nil) -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            cards.isEmpty ? [.line("cards.none", ps2Text("No cards found."))] : cards.map(node)
        }
        folder.onOpen = { [unowned self] in
            self.game = game
            refresh()
        }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("New Memory Card")) { [unowned self] in create() },
                PS2Option(title: ps2Text("Import File")) { [unowned self] in
                    let types = ["ps2", "mcr", "mcd", "bin", "mc2"].compactMap { UTType(filenameExtension: $0) }
                    askForFile(.open(types + [.zip, .data]) { [unowned self] url in Task { await self.take(url) } })
                },
                PS2Option(title: ps2Text("Import Folder")) { [unowned self] in
                    askForFile(.open([.folder]) { [unowned self] url in Task { await self.take(url) } })
                },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in refresh() },
                PS2SettingsHost.inAppSettings(.memoryCards),
            ]
        }
        let title = ps2Text("Memory Cards")
        return PS2Node(key: "cards", title: game == nil ? title : "\(title)  (\(ps2Text("This game")))", kind: .folder(folder))
    }

    /// The slots a card is in, as the line under it.
    static func slots(of name: String) -> String {
        inSlots(name).map { ps2Text("Slot %d", $0) }.joined(separator: "  ")
    }

    private static func inSlots(_ name: String) -> [Int] {
        (1...2).filter { ARMSX2Bridge.memoryCardName(forSlot: $0)?.caseInsensitiveCompare(name) == .orderedSame }
    }

    private static func ownCard(_ slot: Int, of game: ISOEntry) -> String {
        ARMSX2Bridge.getPerGameINIString("MemoryCards", key: "Slot\(slot)_Filename", defaultValue: "", forISO: game.bootName)
    }

    /// A game's own card for a slot; nil gives it back to the card in the slot.
    private func give(_ game: ISOEntry, _ slot: Int, _ card: String?) {
        if let card {
            ARMSX2Bridge.setPerGameINIString("MemoryCards", key: "Slot\(slot)_Filename", value: card, forISO: game.bootName)
            ARMSX2Bridge.setPerGameINIBool("MemoryCards", key: "Slot\(slot)_Enable", value: true, forISO: game.bootName)
        } else {
            for key in ["Filename", "Enable"] { ARMSX2Bridge.deletePerGameINIValue("MemoryCards", key: "Slot\(slot)_\(key)", forISO: game.bootName) }
        }
        refresh()
    }

    /// The rows of a card for the game this list is for.
    private func slots(_ card: Card, of game: ISOEntry) -> [PS2Node] {
        (1...2).flatMap { slot -> [PS2Node] in
            let title = ps2Text("Slot %d", slot), isIn = own[slot]?.caseInsensitiveCompare(card.name) == .orderedSame
            let use = PS2Node(key: "card.slot\(slot)", title: "\(title)  (\(ps2Text("This game")))", kind: .action { [unowned self] in give(game, slot, card.name) },
                              value: { isIn ? ps2Text("Active") : nil })
            guard isIn else { return [use] }
            return [use, PS2Node(key: "card.global\(slot)", title: "\(title)  (\(ps2Text("Use global")))", kind: .action { [unowned self] in give(game, slot, nil) })]
        }
    }

    private func refresh() {
        own = game.map { game in Dictionary(uniqueKeysWithValues: (1...2).map { ($0, Self.ownCard($0, of: game)) }) } ?? [:]
        let folder = URL(fileURLWithPath: ARMSX2Bridge.memoryCardDirectory(), isDirectory: true)
        cards = ARMSX2Bridge.availableMemoryCards().map { name in
            let file = folder.appendingPathComponent(name), isFolder = PS2MemoryCard.isFolder(file)
            let bytes = isFolder ? Self.folderSize(file) : (try? file.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0
            return Card(file: file, isFolder: isFolder, size: PS2Files.size(bytes))
        }.sorted { a, b in
            let (inA, inB) = (Self.inSlots(a.name).first ?? 9, Self.inSlots(b.name).first ?? 9)
            return inA != inB ? inA < inB : a.name.localizedStandardCompare(b.name) == .orderedAscending
        }
        art.cardsChanged(PS2Menus.cards().map(\.file))
    }

    private static func folderSize(_ folder: URL) -> Int {
        let files = FileManager.default.enumerator(at: folder, includingPropertiesForKeys: [.fileSizeKey])
        return (files?.allObjects as? [URL] ?? []).reduce(0) { $0 + ((try? $1.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0) }
    }

    private func node(_ card: Card) -> PS2Node {
        let folder = PS2Folder(.detail) { [unowned self] in
            var list = game.map { slots(card, of: $0) } ?? (1...2).map { slot in
                PS2Node(key: "card.slot\(slot)", title: ps2Text("Slot %d", slot), kind: .action { [unowned self] in
                    // A second Cross takes it out again.
                    let isIn = Self.inSlots(card.name).contains(slot)
                    ARMSX2Bridge.setMemoryCard(name: isIn ? "" : card.name, forSlot: slot, enabled: !isIn)
                    refresh()
                }, value: { Self.inSlots(card.name).contains(slot) ? ps2Text("Active") : nil })
            }
            list.append(backups(card))
            if !card.isFolder {
                list.append(PS2Node(key: "card.export", title: ps2Text("Export"), kind: .action { [unowned self] in askForFile(.save(card.file)) }))
            }
            if Self.inSlots(card.name).isEmpty, !own.values.contains(where: { $0.caseInsensitiveCompare(card.name) == .orderedSame }) {
                list.append(PS2Node(key: "card.delete", title: ps2Text("Delete"), kind: .action { [unowned self] in delete(card) }))
            }
            return list
        }
        return PS2Node(key: "card:\(card.name)", title: card.name, kind: .folder(folder), value: { card.size }, art: .card(slot: 0, file: card.file))
    }

    private func delete(_ card: Card) {
        controller.ask(ps2Text("Delete %@?", card.name)) { [unowned self] in
            // A running game may play from it as its own card, which no slot here shows.
            guard ARMSX2Bridge.areMemoryCardsClosed(), ARMSX2Bridge.deleteMemoryCard(named: card.name) else {
                return controller.tell(ps2Text("Could not delete the memory card. It may be in use."))
            }
            refresh()
            _ = controller.back()
        }
    }

    // MARK: A new card

    private func create() {
        controller.type(ps2Text("Card name")) { [unowned self] typed in
            let name = typed.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return }
            controller.choose("\(ps2Text("New Memory Card"))\n\(name)", [
                PS2Option(title: ps2Text("File")) { [unowned self] in
                    controller.choose("\(ps2Text("Size"))\n\(ps2Text("8 MB is the most compatible. Larger cards work in many but not all games."))",
                                      Self.sizes.map { size in PS2Option(title: "\(size) MB") { [unowned self] in make(name, size, isFolder: false) } })
                },
                PS2Option(title: ps2Text("Folder")) { [unowned self] in make(name, 8, isFolder: true) },
            ])
        }
    }

    private func make(_ name: String, _ size: Int, isFolder: Bool) {
        let isMade = ARMSX2Bridge.createMemoryCard(named: name, sizeMB: size, folder: isFolder)
        refresh()
        controller.tell(ps2Text(isMade ? "Memory card created."
            : "Could not create memory card. Check the name, size, or whether it already exists."), isError: !isMade)
    }

    // MARK: Backups

    private func backups(_ card: Card) -> PS2Node {
        let kept = Backups()
        func read() {
            Task {
                let found = await Task.detached(priority: .userInitiated) {
                    ARMSX2Bridge.memoryCardBackups(forCard: card.name).map {
                        Backup(path: $0.path, takenAt: $0.takenAt, bytes: $0.sizeBytes, isHealthy: $0.isHealthy, game: $0.game)
                    }
                }.value
                kept.list = found
                controller.reload()
            }
        }
        let folder = PS2Folder(.rows) { [unowned self] in
            let auto = PS2Editor.toggle(get: { Self.autoBackup.load() }, set: { Self.autoBackup.write($0) })
            return [
                PS2Node(key: "backups.now", title: ps2Text("Back up now"), kind: .action { [unowned self] in backUp(card, read) }),
                PS2Node(key: "backups.auto", title: ps2Text("Automatic card backups"), kind: .setting(auto),
                        value: { ps2Text(Self.autoBackup.load() ? "On" : "Off") },
                        details: ps2Text("Saves a copy of each memory card every time you start a game, so a card that goes bad can be put back. Only saves a copy when the card is readable and has actually changed.")),
            ] + (kept.list.isEmpty ? [.line("backups.none", ps2Text("No backups of this card yet."), .dim)] : kept.list.map { backup in
                let taken = PS2Clock.stamp(backup.takenAt)
                let about = [ps2Text(backup.isHealthy ? "Verified" : "Unreadable when saved"), PS2Files.size(Int(clamping: backup.bytes)), backup.game]
                return PS2Node(key: "backup:\(backup.path)", title: taken, kind: .action { [unowned self] in restore(card, backup, taken, read) },
                               value: { about.filter { !$0.isEmpty }.joined(separator: "  ") })
            })
        }
        folder.onOpen = read
        return PS2Node(key: "card.backups", title: ps2Text("Backups"), kind: .folder(folder))
    }

    private func isRefusedInGame() -> Bool {
        guard !ARMSX2Bridge.areMemoryCardsClosed() else { return false }
        controller.tell(ps2Text("Stop the game before changing a memory card. It would write over the change."))
        return true
    }

    private func backUp(_ card: Card, _ read: @escaping @MainActor () -> Void) {
        guard !isRefusedInGame() else { return }
        Task {
            let isKept = await controller.work(ps2Text("Back up now")) { ARMSX2Bridge.backUpMemoryCard(atPath: card.file.path) }
            if !isKept { controller.tell(ps2Text("This card can't be read, so it was not backed up.")) }
            read()
        }
    }

    private func restore(_ card: Card, _ backup: Backup, _ taken: String, _ read: @escaping @MainActor () -> Void) {
        guard !isRefusedInGame() else { return }
        let body = ps2Text("\"%1$@\" will be replaced with the copy saved on %2$@.\n\nA copy of the card as it is right now is saved first, so this can be undone.", card.name, taken)
        controller.ask("\(ps2Text("Restore this backup?"))\n\(body)") { [unowned self] in
            Task { [self] in
                let isRestored = await controller.work(ps2Text("Restore")) {
                    ARMSX2Bridge.restoreMemoryCardBackup(backup.path, of: card.name) == nil
                }
                if !isRestored { controller.tell(ps2Text("The card here couldn't be replaced, so it's unchanged.")) }
                refresh()
                read()
            }
        }
    }

    // MARK: Imports

    /// A card is made ready out of the way and only then put among the others.
    private nonisolated static let waiting = FileManager.default.temporaryDirectory.appendingPathComponent("ps2-card-import", isDirectory: true)

    private func take(_ url: URL) async {
        let made = await controller.work(ps2Text("Import")) { Self.prepare(url) }
        guard let made else {
            return controller.tell(ps2Text("That file isn't a memory card ARMSX2 can read, so nothing was replaced."))
        }
        guard let old = cards.first(where: { $0.name.caseInsensitiveCompare(made.lastPathComponent) == .orderedSame }) else {
            return place(made)
        }
        let isClosed = ARMSX2Bridge.areMemoryCardsClosed()
        let body = isClosed ? "A memory card named %@ is already here. Replace it with the imported card, or keep both and give the imported card a new name. The card you replace is backed up first."
            : "A memory card named %@ is already here. Stop the game to replace it, or keep both and give the imported card a new name."
        var buttons = [
            PS2Option(title: ps2Text("Keep both")) { [unowned self] in place(made) },
            PS2Option(title: ps2Text("Cancel")) {},
        ]
        if isClosed { buttons.insert(PS2Option(title: ps2Text("Replace")) { [unowned self] in Task { await replace(old, with: made) } }, at: 0) }
        controller.choose(ps2Text(body, old.name), buttons, focus: buttons.count - 1)
    }

    private nonisolated static func prepare(_ url: URL) -> URL? {
        let files = FileManager.default, isScoped = url.startAccessingSecurityScopedResource()
        defer { if isScoped { url.stopAccessingSecurityScopedResource() } }
        try? files.removeItem(at: waiting)
        do {
            try files.createDirectory(at: waiting, withIntermediateDirectories: true)
            if url.pathExtension.lowercased() == "zip" {
                guard let name = ARMSX2Bridge.extractMemoryCardArchive(at: url, toDirectory: waiting.path) else { return nil }
                let card = waiting.appendingPathComponent(name)
                return isCard(card) ? card : nil
            }
            // The core lists a card only under one of its own file types.
            let isNamed = ["ps2", "mcr", "mcd", "bin", "mc2"].contains(url.pathExtension)
            let card = waiting.appendingPathComponent(isNamed ? url.lastPathComponent : url.lastPathComponent + ".ps2")
            guard isCard(url) else { return nil }
            try files.copyItem(at: url, to: card)
            return card
        } catch {
            return nil
        }
    }

    /// A folder card by its superblock, a file card by its size: 8 to 64 MB with the pages' spare bytes,
    /// or a PS1 card's 128 KB.
    nonisolated static func isCard(_ url: URL) -> Bool {
        if (try? url.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true {
            return FileManager.default.fileExists(atPath: url.appendingPathComponent(superblock).path)
        }
        let size = (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0
        return size == 131_072 || [1, 2, 4, 8].contains { size == $0 * 8_650_752 }
    }

    /// Puts an imported card among the others, under a name none of them has.
    private func place(_ made: URL) {
        let folder = URL(fileURLWithPath: ARMSX2Bridge.memoryCardDirectory(), isDirectory: true)
        let stem = made.deletingPathExtension().lastPathComponent, type = made.pathExtension
        var file = folder.appendingPathComponent(made.lastPathComponent), count = 2
        while FileManager.default.fileExists(atPath: file.path) {
            file = folder.appendingPathComponent("\(stem)-\(count).\(type)")
            count += 1
        }
        do { try FileManager.default.moveItem(at: made, to: file) } catch {
            return controller.tell(error.localizedDescription)
        }
        refresh()
        imported(file.lastPathComponent, isReplaced: false)
    }

    private func replace(_ old: Card, with made: URL) async {
        let isReplaced = await controller.work(ps2Text("Replace")) {
            // Refused with a game open, or when the card there can't be kept first.
            guard PS2Saves.keep(old.file) else { return false }
            return (try? FileManager.default.replaceItemAt(old.file, withItemAt: made)) != nil
        }
        refresh()
        guard isReplaced else { return controller.tell(ps2Text("The card here couldn't be replaced, so it's unchanged.")) }
        imported(old.name, isReplaced: true)
    }

    /// Games only read the slots, so a new card is offered one: of the game this list is for, else of all games.
    private func imported(_ name: String, isReplaced: Bool) {
        controller.reload()
        var text = [ps2Text(isReplaced ? "Replaced %@" : "Imported %@", name)]
        if isReplaced { text.append(ps2Text("The card it replaced is backed up in %@.", ps2Text("Backups"))) }
        let isIn = game == nil ? !Self.inSlots(name).isEmpty : own.values.contains { $0.caseInsensitiveCompare(name) == .orderedSame }
        guard !isIn else {
            text.append(ps2Text("It's in a slot, so games use it now."))
            return controller.tell(text.joined(separator: "\n"), isError: false)
        }
        text.append(ps2Text("Games only use the cards in %1$@ and %2$@. Put this one in a slot to play with its saves.", ps2Text("Slot %d", 1), ps2Text("Slot %d", 2)))
        controller.choose(text.joined(separator: "\n"), (1...2).map { slot in
            PS2Option(title: ps2Text("Slot %d", slot)) { [unowned self] in
                if let game { return give(game, slot, name) }
                ARMSX2Bridge.setMemoryCard(name: name, forSlot: slot, enabled: true)
                refresh()
            }
        } + [PS2Option(title: ps2Text("Not now")) {}])
    }
}
#endif
