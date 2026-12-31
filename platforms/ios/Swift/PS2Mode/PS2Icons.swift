// PS2Icons.swift — PS2 Mode's Icon Museum and Online Icons
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import UIKit

/// Every save icon there is on the cards, from the discs and from Online Icons, in the Browser's room, the
/// bookmarked one first. Cross shows one large with where it came from; Triangle bookmarks it or shuffles
/// the room.
@MainActor
final class PS2IconMuseum {
    private static let bookmarkKey = "ps2.iconMuseum.bookmark"

    private let controller: PS2Controller
    private var bookmark = UserDefaults.standard.string(forKey: PS2IconMuseum.bookmarkKey)
    private var icons: [PS2Node] = [], isShuffled = false
    /// As the room shows them; nil until the cards have been read.
    private var shown: [PS2Node]?

    init(_ controller: PS2Controller) { self.controller = controller }

    func node() -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            guard let shown else { return [.line("museum.loading", ps2Text("Reading your memory cards…"), .dim)] }
            return shown.isEmpty ? [.line("museum.empty", ps2Text("No save icons were found on your memory cards."), .dim)] : shown
        }
        folder.onOpen = { [unowned self] in Task { await self.read() } }
        folder.tools = { [unowned self] in
            [PS2Option(title: ps2Text("Shuffle")) { [unowned self] in
                isShuffled.toggle()
                arrange()
            }]
        }
        return PS2Node(key: "museum", title: ps2Text("Icon Museum"), kind: .folder(folder))
    }

    /// What the icons are and where they come from.
    static func about() -> PS2Node {
        let folder = PS2Folder(.text) {
            var text = ps2Text("Games show their PS2 save icon instead of box art, from your memory cards, the game's disc or Online Icons.\n\nIcon Museum shows every icon you have. Bookmark one to open there next time.\n\nIcons: PS2 Icon Open Database (ps2iodb.com), by Issun and its contributors.")
#if !ARMSX2_APP_STORE
            text += "\n\n" + ps2Text("Online Icons counts downloads anonymously for Popular Today.")
#endif
            return PS2Node.paragraphs("coversinfo", text)
        }
        return PS2Node(key: "coversinfo", title: ps2Text("Memory card covers"), kind: .folder(folder))
    }

    private func read() async {
        let online = PS2OnlineIcons.shared
        await online.readLists()
        let folder = URL(fileURLWithPath: ARMSX2Bridge.memoryCardDirectory(), isDirectory: true)
        let cards = ARMSX2Bridge.availableMemoryCards().map { folder.appendingPathComponent($0) }, games = GameLibraryModel.shared.games
        let (saves, discs) = await Task.detached(priority: .userInitiated) {
            let saves = cards.flatMap { card in PS2MemoryCard.saves(card).map { (card: card, save: $0) } }
                .sorted { $0.save.modified > $1.save.modified }
            let saved = Set(saves.compactMap { PS2Covers.serial(ofFolder: $0.save.folder) })
            // Only what the Browser has found on them so far: a search takes seconds a disc.
            let discs = games.compactMap { game -> (game: ISOEntry, file: URL)? in
                guard let url = game.fileURL, let serial = game.metadata[.serial]?.uppercased().filter({ $0.isLetter || $0.isNumber }),
                      !saved.contains(serial) else { return nil }
                // An empty file says there is none.
                guard let file = PS2DiscIcons.file(for: url), ((try? file.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0) > 0 else { return nil }
                return (game, file)
            }.sorted { $0.game.displayName.localizedStandardCompare($1.game.displayName) == .orderedAscending }
            return (saves, discs)
        }.value
        icons = saves.map { card, save in
            node("card:\(card.lastPathComponent)|\(save.folder)", save.title, card.deletingPathExtension().lastPathComponent,
                 .save(card: card, folder: save.folder))
        }
        icons += discs.map { game, file in
            node("disc:\(game.name)", game.displayName, ps2Text("from the disc"), .icon(key: file.path) {
                (try? Data(contentsOf: file)).flatMap { PS2Icon([UInt8]($0)) }.map { ($0, nil) }
            })
        }
        icons += online.catalog.filter { online.installed.contains($0.hash) }.map { entry in
            let by = entry.contributors.isEmpty ? ps2Text("PS2IODB") : ps2Text("PS2IODB, by %@", entry.contributors)
            return node("online:\(entry.key)", entry.title, entry.label.isEmpty ? by : "\(entry.label)  \(by)",
                        .icon(key: "installed:\(entry.hash)") { PS2OnlineIcons.read(entry.hash) })
        }
        arrange()
        controller.reload()
    }

    private func arrange() {
        shown = isShuffled ? icons.shuffled() : icons.filter { $0.key == bookmark } + icons.filter { $0.key != bookmark }
    }

    private func node(_ key: String, _ title: String, _ origin: String, _ art: PS2Art) -> PS2Node {
        let folder = PS2Folder(.detail) { [unowned self] in
            [PS2Node(key: "museum.bookmark", title: ps2Text(bookmark == key ? "Bookmarked" : "Bookmark"),
                     kind: .action { [unowned self] in toggleBookmark(key) })]
        }
        return PS2Node(key: key, title: title, kind: .folder(folder), value: { origin },
                       options: [PS2Option(title: ps2Text("Bookmark")) { [unowned self] in toggleBookmark(key) }], art: art)
    }

    private func toggleBookmark(_ key: String) {
        bookmark = bookmark == key ? nil : key
        UserDefaults.standard.set(bookmark, forKey: Self.bookmarkKey)
        if !isShuffled { arrange() }
    }
}

/// Online Icons in the Browser's room: Popular Today, All, My games or Downloaded. Cross on one gets it or
/// takes it off the device; Triangle switches what is shown, searches, or gets them all.
@MainActor
final class PS2OnlineIconsPage {
    private enum Filter: CaseIterable {
        case popular, all, mine, installed

        @MainActor var title: String {
            switch self {
            case .popular: ps2Text("Popular Today")
            case .all: ps2Text("All")
            case .mine: ps2Text("My Games")
            case .installed: ps2Text("Downloaded")
            }
        }
    }

    /// What the list was last made from: thousands of icons, so made again only when this changes.
    private struct Source: Equatable {
        let filter: Filter, query: String, changes: Int, mine: Set<String>
    }

    private let controller: PS2Controller
    private let icons = PS2OnlineIcons.shared
    private var filter = Filter.all, query = "", isSyncing = false
    private var source: Source?, shown: [PS2Node] = []
    private var download: Task<Void, Never>?

    init(_ controller: PS2Controller) { self.controller = controller }

    func node() -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in list() }
        folder.onOpen = { [unowned self] in
            isSyncing = true
            Task { [self] in
                await icons.sync()
                isSyncing = false
                controller.reload()
                await icons.readPopular()
            }
        }
        folder.tools = { [unowned self] in
            let search = ps2Text("Search titles, saves, contributors or serials"), removeAll = ps2Text("Remove all")
            return Filter.allCases.map { filter in
                PS2Option(title: filter.title) { [unowned self] in self.filter = filter }
            } + [
                PS2Option(title: search) { [unowned self] in
                    controller.type(search, query) { [unowned self] in query = $0.trimmingCharacters(in: .whitespaces) }
                },
                PS2Option(title: ps2Text("Download All")) { [unowned self] in run { [icons] in await icons.installAll($0) } },
                PS2Option(title: ps2Text("Download my games")) { [unowned self] in
                    let missing = mine.subtracting(icons.installed)
                    if !missing.isEmpty { run { [icons] in await icons.install(Array(missing), $0) } }
                },
                PS2Option(title: removeAll) { [unowned self] in
                    controller.ask("\(ps2Text("Online Icons"))\n\(removeAll)") { [unowned self] in
                        Task { [self] in
                            await icons.removeAll()
                            controller.reload()
                        }
                    }
                },
            ]
        }
        return PS2Node(key: "onlineicons", title: ps2Text("Online Icons"), kind: .folder(folder))
    }

    /// The icons for the library's games.
    private var mine: Set<String> {
        Set(GameLibraryModel.shared.games.compactMap { $0.metadata[.serial].flatMap { icons.hash(for: $0) } })
    }

    private func list() -> [PS2Node] {
        guard !icons.catalog.isEmpty else {
            return [.line("online.none", ps2Text(isSyncing ? "Getting the list of icons…" : "Can't reach the icon server right now."), .dim)]
        }
        let now = Source(filter: filter, query: query, changes: icons.changes, mine: mine)
        if now != source {
            source = now
            shown = matches(now).map(node)
        }
        return shown.isEmpty ? [.line("online.none", ps2Text("No icons match."), .dim)] : shown
    }

    private func matches(_ source: Source) -> [PS2OnlineIcons.Entry] {
        let entries = switch source.filter {
        case .popular: icons.popular.compactMap { hash in icons.catalog.first { $0.hash == hash } }
        case .all: icons.catalog
        case .mine: icons.catalog.filter { source.mine.contains($0.hash) }
        case .installed: icons.catalog.filter { icons.installed.contains($0.hash) }
        }
        guard !source.query.isEmpty else { return entries }
        let ofSerial = icons.hash(for: source.query)
        return entries.filter { entry in
            entry.hash == ofSerial || [entry.title, entry.label, entry.contributors].contains { $0.localizedCaseInsensitiveContains(source.query) }
        }
    }

    private func node(_ entry: PS2OnlineIcons.Entry) -> PS2Node {
        let hash = entry.hash
        let about = [entry.label, entry.contributors.isEmpty ? "" : ps2Text("by %@", entry.contributors)].filter { !$0.isEmpty }.joined(separator: "  ")
        let folder = PS2Folder(.detail) { [unowned self] in
            icons.installed.contains(hash)
                ? [PS2Node(key: "online.remove", title: ps2Text("Delete"), kind: .action { [unowned self] in icons.remove(hash) })]
                : [PS2Node(key: "online.get", title: ps2Text("Get"), kind: .action { [unowned self] in
                    run { [icons] in await icons.install([hash], $0) }
                })]
        }
        return PS2Node(key: "online:\(entry.key)", title: entry.title, kind: .folder(folder), value: { about.isEmpty ? nil : about },
                       art: .icon(key: "online:\(hash)") { await PS2OnlineIcons.preview(hash) })
    }

    /// Runs a download under the console's bar; Circle stops it, and what it brought stays.
    private func run(_ work: @escaping @MainActor (@escaping PS2OnlineIcons.OnProgress) async -> String?) {
        let bar = controller.startProgress(ps2Text("Online Icons")) { [unowned self] in download?.cancel() }
        download = Task { [self] in
            // A locked phone suspends the app, and the download with it.
            let app = UIApplication.shared, keepsAwake = !app.isIdleTimerDisabled
            app.isIdleTimerDisabled = true
            let failure = await work { done, total, isBytes in
                bar.fraction = total > 0 ? Double(done) / Double(total) : nil
                bar.detail = if !isBytes {
                    ps2Text("%1$@ of %2$@ icons", done.formatted(), total.formatted())
                } else if total > 0 {
                    ps2Text("%1$@ of %2$@", PS2Files.size(done), PS2Files.size(total))
                } else {
                    PS2Files.size(done)
                }
            }
            if keepsAwake { app.isIdleTimerDisabled = false }
            controller.finish(bar)
            if let failure { controller.tell(ps2Text("The download failed: %@.", failure)) }
            controller.reload()
        }
    }
}
#endif
