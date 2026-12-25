// PS2Patches.swift — a game's patches and cheats in PS2 Mode: downloaded, imported, and switched one by one
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import UIKit

/// Cheats & Patches on the app's own store, which holds one game at a time. A game's page has the switches
/// for all games, the downloads and what is installed; Triangle imports a file. System Configuration has
/// the same switches, and the library to pick a game from.
@MainActor
final class PS2Patches {
    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private var download: Task<Void, Never>?
    /// What the search found for the open game, and what is chosen of it.
    private var found: [PS2FoundPatch] = [], chosen: Set<String> = []
    /// What ARMSX2 ships for it; nil when a file of the player's own stands in for that.
    private var bundled: String?
    private var draft = ""
    /// Read as a list opens, as asking takes the achievements' lock.
    private var isHardcore = false
    private var hardcoreNote: String?
    private var store: PatchStore { .shared }

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    // MARK: The lists

    /// For System Configuration.
    func node() -> PS2Node {
        let games = PS2Folder(.grid) { [unowned self] in
            let games = GameLibraryModel.shared.games
                .sorted { $0.displayName.localizedStandardCompare($1.displayName) == .orderedAscending }
            guard !games.isEmpty else { return [.line("patches.games.none", ps2Text("No games in the library yet."))] }
            return games.map { game in
                PS2Node(key: "patches:\(game.id)", title: game.displayName, kind: .folder(page(game.bootName, .library)),
                        value: { game.metadata[.serial] }, art: .game(game))
            }
        }
        let folder = PS2Folder(.rows) { [unowned self] in
            [options(), PS2Node(key: "patches.games", title: ps2Text("Games"), kind: .folder(games)), Self.disclaimer]
        }
        folder.onOpen = { [unowned self] in readHardcore() }
        return PS2Node(key: "patches", title: ps2Text("Cheats & Patches"), kind: .folder(folder))
    }

    /// For one game, by its boot name; `.inGame` for the one that runs.
    func node(iso: String, _ context: CheatsPatchesLaunchContext = .library) -> PS2Node {
        PS2Node(key: "patches", title: ps2Text("Cheats & Patches"), kind: .folder(page(iso, context)))
    }

    private func page(_ iso: String, _ context: CheatsPatchesLaunchContext) -> PS2Folder {
        let folder = PS2Folder(.rows) { [unowned self] in
            // The notes come after a choice: a list opens at its first one, which long notes would push out of sight.
            var list = [options(), Self.disclaimer]
            let guidance = store.identityState.guidance
                ?? (store.canManageInstalledFiles ? nil : "Patch storage is not ready for this game. Try again in a moment.")
            if let guidance { list.append(.line("patches.guidance", ps2Text(guidance), .dim)) }
            if let hardcoreNote { list.append(.line("patches.hardcore", hardcoreNote, .dim)) }
            if store.hasConfiguredPatchDatabase { list.append(downloads(asCheat: false, iso)) }
            if store.hasConfiguredCheatDatabase { list.append(downloads(asCheat: true, iso)) }
            list.append(online(iso))
            if let bundled, case .valid(let entries) = PnachParser.parse(bundled) { list.append(own(bundled, entries, iso, context)) }
            return list + [installed()]
        }
        folder.onOpen = { [unowned self] in
            (found, chosen) = ([], [])
            load(iso, context)
        }
        folder.onClose = { [unowned self] in
            download?.cancel()
            store.releasePresentationResources()
        }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("Import File")) { [unowned self] in
                    controller.choose(ps2Text("Import As"), [
                        PS2Option(title: ps2Text("Patch")) { [unowned self] in importFile(asCheat: false, iso) },
                        PS2Option(title: ps2Text("Cheat")) { [unowned self] in importFile(asCheat: true, iso) },
                    ])
                },
                PS2Option(title: ps2Text("Import folder of cheats…")) { [unowned self] in
                    askForFile(.open([.folder]) { [unowned self] in importFolder($0, iso) })
                },
                PS2Option(title: ps2Text("New patch file")) { [unowned self] in
                    controller.choose(ps2Text("Import As"), [
                        PS2Option(title: ps2Text("Patch")) { [unowned self] in write(asCheat: false, iso) },
                        PS2Option(title: ps2Text("Cheat")) { [unowned self] in write(asCheat: true, iso) },
                    ])
                },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in load(iso, context) },
            ]
        }
        return folder
    }

    private static var disclaimer: PS2Node {
        .line("patches.disclaimer", ps2Text("Cheats and patches written for older cores (AetherSX2 / NetherSX2 1.7) can freeze, crash or glitch games on this newer core. If a game misbehaves, turn patches and cheats off and test again before reporting it. If it only happens with them on, it's the patch."), .dim)
    }

    private func load(_ iso: String, _ context: CheatsPatchesLaunchContext) {
        store.dismissMessage()
        store.loadInstalled(forISO: iso, launchContext: context)
        // The core reads its own only when no patch file of the player's is there.
        bundled = store.fileText(asCheat: false) == nil ? ARMSX2Bridge.bundledPatches(forISO: context == .inGame ? nil : iso) : nil
        readHardcore()
    }

    private func readHardcore() {
        isHardcore = PatchStore.hardcoreBlocksPnachContent()
        hardcoreNote = if isHardcore {
            ps2Text("Hardcore Mode is on. Cheats and most patches are blocked, but widescreen and 60fps patches from a trusted database can still be enabled.")
        } else if PatchStore.hardcorePendingRestart() {
            ps2Text("Hardcore Mode is switched on but has not taken hold yet. Anything enabled here still works until you boot a game, and will stop then.")
        } else {
            nil
        }
    }

    // MARK: The switches for all games

    /// One of the app's own settings, on or off.
    static func toggle(_ key: String, _ title: String, _ setting: ReferenceWritableKeyPath<SettingsStore, Bool>, _ details: String) -> PS2Node {
        let settings = SettingsStore.shared
        return PS2Node(key: key, title: title,
                       kind: .setting(.toggle(get: { settings[keyPath: setting] }, set: { settings[keyPath: setting] = $0 })),
                       value: { ps2Text(settings[keyPath: setting] ? "On" : "Off") }, details: details)
    }

    private func options() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            let restart = ps2Text("Restart the game to apply.")
            var cheats = Self.toggle("patches.cheats", ps2Text("Enable PNACH Cheats"), \.enableCheats, restart)
            if isHardcore {
                cheats.value = { ps2Text("Off") }
                cheats.details = ps2Text("Hardcore Mode is turning cheats off. Switch it off in RetroAchievements to use them again.")
                cheats.isEnabled = false
            }
            return [
                cheats,
                Self.toggle("patches.widescreen", ps2Text("Widescreen Patches"), \.enableWidescreenPatches, restart),
                Self.toggle("patches.noInterlace", ps2Text("No-Interlacing Patches"), \.enableNoInterlacingPatches, restart),
                Self.toggle("patches.hostFs", ps2Text("Enable Host Filesystem"), \.hostFilesystem,
                            ps2Text("Lets PS2 homebrew and ELF tools open files through the host: device.")),
            ]
        }
        return PS2Node(key: "patches.options", title: ps2Text("Options"), kind: .folder(folder))
    }

    // MARK: What is installed

    private func installed() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            let entries = store.installed
            guard !entries.isEmpty else {
                return [.line("patches.none", ps2Text(store.canManageInstalledFiles
                    ? "No cheats or patches are installed for this game yet." : "No installed entries are available yet."), .dim)]
            }
            var list: [PS2Node] = []
            if entries.contains(where: { !$0.isLegacy }) {
                list = [
                    PS2Node(key: "patches.allOn", title: ps2Text("Enable All"), kind: .action { [unowned self] in store.setAllNamedEntries(enabled: true) }),
                    PS2Node(key: "patches.allOff", title: ps2Text("Disable All"), kind: .action { [unowned self] in store.setAllNamedEntries(enabled: false) }),
                ]
            }
            for group in PatchDisplayGroup.allCases {
                let own = entries.filter { $0.displayGroup == group }
                guard !own.isEmpty else { continue }
                list.append(.line("patches.group\(group.rawValue)", ps2Text(group.title), .dim))
                list += own.map(node)
            }
            for isCheat in [false, true] {
                let count = entries.filter { $0.isCheat == isCheat }.count
                if count > 0 { list += [edit(asCheat: isCheat), removal(asCheat: isCheat, count)] }
            }
            return list
        }
        return PS2Node(key: "patches.installed", title: "\(ps2Text("Installed")) (\(store.installed.count))", kind: .folder(folder))
    }

    private func node(_ entry: PatchEntry) -> PS2Node {
        // One without a name is always on, and goes only with its file.
        guard !entry.isLegacy else {
            return .line("patches.entry:\(entry.id)", "\(ps2Text(entry.displayTitle)) (\(ps2Text("Legacy")))", .dim)
        }
        let store = store, isAllowed = !isHardcore || PatchStore.hardcoreAllowsPatch(entry)
        let isOn: @MainActor () -> Bool = { store.installed.first { $0.id == entry.id }?.enabled == true }
        let toggle = PS2Editor.toggle(get: isOn, set: { [unowned self] want in
            guard want != isOn() else { return }
            store.toggle(entry)
            tellResult()
        })
        let remove = PS2Option(title: ps2Text("Remove Entry"), direct: true) { [unowned self] in
            controller.ask("\(ps2Text("Remove this entry?"))\n\(entry.name)\n\n\(ps2Text("This removes only this entry from its file. All other entries are kept."))") { [unowned self] in
                store.removeEntry(entry)
                removed()
            }
        }
        let about = [entry.summary, "\(ps2Text(entry.displayCategory.title))  \(entry.sourceDisplayName)"]
        return PS2Node(
            key: "patches.entry:\(entry.id)", title: entry.name, kind: .setting(toggle),
            value: { ps2Text(!isOn() ? "Off" : isAllowed ? "On" : "Suppressed by Hardcore") },
            details: about.filter { !$0.isEmpty }.joined(separator: "\n"), options: [remove], isEnabled: entry.enabled || isAllowed
        )
    }

    private func removal(asCheat: Bool, _ count: Int) -> PS2Node {
        PS2Node(key: "patches.remove.\(asCheat)", title: ps2Text(asCheat ? "Remove Cheat File" : "Remove Patch File"), kind: .action { [unowned self] in
            let title = ps2Text(asCheat ? "Remove installed cheat file?" : "Remove installed patch file?")
            let entries = count == 1 ? ps2Text("1 entry") : ps2Text("%d entries", count)
            let body = ps2Text(asCheat ? "This removes the complete cheat file and %@ in it. This cannot be undone."
                : "This removes the complete patch file and %@ in it. This cannot be undone.", entries)
            controller.ask("\(title)\n\(body)") { [unowned self] in
                store.removeInstalledFile(asCheat: asCheat)
                removed()
            }
        })
    }

    /// Leaves the list once nothing is left in it.
    private func removed() {
        if store.installed.isEmpty { _ = controller.back() }
        tellResult()
    }

    /// Shows what the store says of the last thing done.
    private func tellResult() {
        guard store.showMessage, let message = store.lastMessage else { return }
        store.dismissMessage()
        controller.tell(ps2Text(message), isError: store.lastMessageKind == .error)
    }

    // MARK: One by one from the collections

    private func online(_ iso: String) -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            var list: [PS2Node] = []
            if !found.isEmpty {
                list.append(PS2Node(key: "patches.online.install", title: "\(ps2Text("Install selected")) (\(chosen.count))",
                                    kind: .action { [unowned self] in installChosen(iso) }, isEnabled: !chosen.isEmpty))
            }
            list += [
                PS2Node(key: "patches.online.fetch", title: ps2Text(found.isEmpty ? "Find patches & cheats for this game" : "Refresh"),
                        kind: .action { [unowned self] in search(iso) }),
                PS2Node(key: "patches.online.large", title: ps2Text("Search the large cheat database"),
                        kind: .action { [unowned self] in searchLarge(iso) },
                        details: ps2Text("About 11,000 more cheat files. The first search downloads a 6 MB list; after that it is quick for a week.")),
            ]
            for isCheat in [false, true] {
                let own = found.filter { $0.isCheat == isCheat }
                if !own.isEmpty {
                    list.append(PS2Node(key: "patches.online.\(isCheat)", title: "\(ps2Text(isCheat ? "Cheats" : "Patches")) (\(own.count))",
                                        kind: .folder(PS2Folder(.rows) { [unowned self] in own.map(choice) })))
                }
            }
            return list
        }
        return PS2Node(key: "patches.online", title: ps2Text("Browse online"), kind: .folder(folder),
                       isEnabled: store.identityState.canUseDatabase && store.canManageInstalledFiles)
    }

    private func choice(_ patch: PS2FoundPatch) -> PS2Node {
        let isOn: @MainActor () -> Bool = { [unowned self] in chosen.contains(patch.id) }
        return PS2Node(
            key: "patches.found:\(patch.id)", title: patch.name,
            kind: .setting(.toggle(get: isOn, set: { [unowned self] in if $0 { chosen.insert(patch.id) } else { chosen.remove(patch.id) } })),
            value: { ps2Text(isOn() ? "On" : "Off") }, details: [patch.summary, patch.source].filter { !$0.isEmpty }.joined(separator: "\n")
        )
    }

    private func search(_ iso: String) {
        let serial = store.currentSerial, crc = store.currentCRC, title = store.currentTitle
        // The app's own sources, then those Android searches too; some name a file by its CRC alone.
        let patches = ["https://raw.githubusercontent.com/PCSX2/pcsx2_patches/main/patches/${crc}.pnach",
                       "https://raw.githubusercontent.com/Gabominated/PCSX2/main/PCSX2%20Patches/${serial}_${crc}.pnach",
                       "https://raw.githubusercontent.com/Gabominated/PCSX2/main/PCSX2%20Patches/${crc}.pnach"]
        let templates = (store.patchDatabaseURLTemplates + patches).map { ($0, false) } + store.cheatDatabaseURLTemplates.map { ($0, true) }
        let addresses = templates.compactMap { template, isCheat in
            store.resolvedDatabaseURL(template: template, serial: serial, crc: crc, title: title).map {
                (source: template.contains("Gabominated") ? "Gabominated" : PatchSource.databaseName(forTemplate: template), isCheat: isCheat, url: $0)
            }
        }
        look(iso, ps2Text("Searching the community repos…"), none: ps2Text("No patch found in any configured database."),
             unreachable: ps2Text("Could not reach the online patch sources. Try again in a few minutes."), isNew: true) { finder in
            await (finder.find(serial: serial, crc: crc, at: addresses), finder.isUnreachable(PS2PatchFinder.cheats))
        }
    }

    private func searchLarge(_ iso: String) {
        let serial = store.currentSerial, crc = store.currentCRC, known = found
        look(iso, ps2Text("Searching the large cheat database…"), none: ps2Text("The large cheat database has no more cheats for this game."),
             unreachable: ps2Text("Could not reach the large cheat database. Try again in a few minutes.")) { finder in
            await (PS2PatchFinder.unique(known + finder.cheats(in: PS2PatchFinder.large, serial: serial, crc: crc)), finder.isUnreachable([PS2PatchFinder.large]))
        }
    }

    /// Searches while its bar is up; Circle stops it. `none` is said when it adds nothing to what was found.
    private func look(_ iso: String, _ message: String, none: String, unreachable: String, isNew: Bool = false,
                      _ find: @escaping @Sendable (PS2PatchFinder) async -> (found: [PS2FoundPatch], isUnreachable: Bool)) {
        let shown = controller.startProgress(message) { [unowned self] in download?.cancel() }
        download = Task { [self, controller] in
            let result = await find(.shared)
            controller.finish(shown)
            guard !Task.isCancelled, store.isoName == iso else { return }
            // Without a connection what was found before stays.
            if result.isUnreachable, result.found.isEmpty { return controller.tell(unreachable) }
            let isMore = result.found.count > (isNew ? 0 : found.count)
            found = result.found
            chosen.formIntersection(found.map(\.id))
            if !isMore { controller.tell(result.isUnreachable ? unreachable : none) }
            controller.reload()
        }
    }

    private func installChosen(_ iso: String) {
        let picked = found.filter { chosen.contains($0.id) }
        for isCheat in [false, true] {
            let own = picked.filter { $0.isCheat == isCheat }
            guard !own.isEmpty else { continue }
            // Trusted in Hardcore only when all of it comes from a trusted source.
            let sources = Set(own.map(\.source)).sorted().joined(separator: ", ")
            let outcome = store.writePatch(text: own.map(\.body).joined(separator: "\n\n"), forISO: iso, asCheat: isCheat,
                                           autoEnable: true, source: .database, sourceDetail: sources)
            guard outcome.isSuccess else { return controller.tell(ps2Text(outcome.message)) }
        }
        chosen = []
        load(iso, store.launchContext)
        controller.tell("\(ps2Text("Installed")) (\(picked.count))\n\(ps2Text("Restart the game to apply."))", isError: false)
        controller.reload()
    }

    // MARK: ARMSX2's own

    private func own(_ text: String, _ entries: [ParsedPatchEntry], _ iso: String, _ context: CheatsPatchesLaunchContext) -> PS2Node {
        let folder = PS2Folder(.text) { [unowned self] in
            var list = [PS2Node.line("patches.bundled.explain", ps2Text("These ship inside ARMSX2 and are applied to this game automatically; you didn't install them. Ones with no name are always on and can't be switched off individually."))]
            list += entries.map { entry in
                .line("patches.bundled:\(entry.id)", entry.isLegacy ? "\(ps2Text("Legacy")) (\(ps2Text("always on, no name to switch")))" : entry.name)
            }
            list.append(PS2Node(key: "patches.bundled.extract", title: ps2Text("Copy to my patches (makes them editable)"), kind: .action { [unowned self] in
                let outcome = store.writePatch(text: text, forISO: iso, asCheat: false, autoEnable: false, source: .database,
                                               sourceDetail: PatchSource.databaseName(forTemplate: PatchStore.defaultPatchDatabaseURLTemplate))
                guard outcome.isSuccess else { return controller.tell(ps2Text("Couldn't copy the bundled patch file.")) }
                _ = controller.back()
                load(iso, context)
                controller.tell(ps2Text("Copied. The bundled version is now ignored, so switch the cheats off individually above."), isError: false)
            }))
            return list
        }
        return PS2Node(key: "patches.bundled", title: ps2Text("Bundled with ARMSX2"), kind: .folder(folder))
    }

    // MARK: Writing a file

    private func edit(asCheat: Bool) -> PS2Node {
        PS2Node(key: "patches.edit.\(asCheat)", title: "\(ps2Text("Edit")): \(ps2Text(asCheat ? "Cheats" : "Patches"))", kind: .action { [unowned self] in
            openEditor("\(ps2Text("Edit")): \(ps2Text(asCheat ? "Cheats" : "Patches"))", store.fileText(asCheat: asCheat) ?? "") { [unowned self] in
                store.replaceFile(with: $0, asCheat: asCheat)
            }
        })
    }

    private func write(asCheat: Bool, _ iso: String) {
        openEditor(ps2Text("New patch file"), "") { [unowned self] text in
            // Lines pasted without a name get one, so they can be switched; each time another.
            let taken = Set(store.installed.map { $0.name.lowercased() })
            let word = ps2Text(asCheat ? "Cheat" : "Patch"), number = (1...).first { !taken.contains("\(word) \($0)".lowercased()) } ?? 1
            let outcome = store.writePatch(text: PnachParser.wrappingLegacyPatches(text, header: "\(word) \(number)"), forISO: iso,
                                           asCheat: asCheat, autoEnable: true, source: .local)
            if outcome.isSuccess { load(iso, store.launchContext) }
            return outcome
        }
    }

    /// The file's text as a page: pasted into, or a line typed, under what is there.
    private func openEditor(_ title: String, _ text: String, save: @escaping @MainActor (String) -> PatchStore.InstallOutcome) {
        draft = text.replacingOccurrences(of: "\r\n", with: "\n")
        func add(_ text: String) {
            guard !text.isEmpty else { return }
            while draft.last?.isWhitespace == true { draft.removeLast() }
            draft += draft.isEmpty ? text : "\n\(text)"
            controller.reload()
        }
        let line = "patch=1,EE,00000000,extended,00000000"
        let folder = PS2Folder(.text) { [unowned self] in
            let lines = draft.split(separator: "\n", omittingEmptySubsequences: false)
            return [
                PS2Node(key: "patches.editor.paste", title: ps2Text("Paste"), kind: .action { add(UIPasteboard.general.string ?? "") }),
                PS2Node(key: "patches.editor.type", title: line, kind: .action { [unowned self] in controller.type(line) { add($0) } }),
                PS2Node(key: "patches.editor.save", title: ps2Text("Save"), kind: .action { [unowned self] in
                    let outcome = save(draft)
                    guard outcome.isSuccess else { return controller.tell(ps2Text(outcome.message)) }
                    _ = controller.back()
                    controller.tell(ps2Text("Saved"), isError: false)
                    controller.reload()
                }),
                PS2Node(key: "patches.editor.cancel", title: ps2Text("Cancel"), kind: .action { [unowned self] in _ = controller.back() }),
            ] + (lines.count > Self.shownLines ? [.line("patches.editor.more", "…", .dim)] : [])
                // The end of a long one, where what was added is.
                + lines.suffix(Self.shownLines).enumerated().map { .line("patches.editor.\($0.offset)", $0.element.isEmpty ? " " : String($0.element), .dim) }
        }
        controller.push(PS2Node(key: "patches.editor", title: title, kind: .folder(folder)))
    }

    private static let shownLines = 200

    // MARK: Downloads and imports

    private func downloads(asCheat: Bool, _ iso: String) -> PS2Node {
        let isAgain = store.installed.contains { $0.source == .database && $0.isCheat == asCheat }
        let title = asCheat ? ps2Text(isAgain ? "Reinstall Cheats" : "Download Cheats") : ps2Text(isAgain ? "Reinstall Patches" : "Download Patches")
        return PS2Node(
            key: "patches.download.\(asCheat)", title: title, kind: .action { [unowned self] in fetch(asCheat: asCheat, iso) },
            details: ps2Text("Downloads query every configured source and merge results into one file after making a backup. Patches must match this game’s region and version."),
            isEnabled: store.identityState.canUseDatabase && store.canManageInstalledFiles
        )
    }

    private func fetch(asCheat: Bool, _ iso: String) {
        store.dismissMessage()
        let shown = controller.startProgress(ps2Text("Downloading…")) { [unowned self] in download?.cancel() }
        download = Task { [self, controller] in
            await store.downloadFromDatabase(forISO: iso, asCheat: asCheat)
            controller.finish(shown)
            // The page may have closed since; a download stopped halfway can have installed something.
            guard store.isoName == iso else { return }
            if Task.isCancelled { store.loadInstalled(forISO: iso) }
            tellResult()
            controller.reload()
        }
    }

    /// Every patch and cheat file in a folder; one named for another game goes to that game.
    private func importFolder(_ folder: URL, _ iso: String) {
        let crc = store.currentCRC.uppercased()
        // The library's games by their CRC, as the core names their files.
        let names = Dictionary(GameLibraryModel.shared.games.compactMap { game -> (String, String)? in
            let crc = PadLayoutGameIdentity.normalizedCRC(game.metadata[.crc]), serial = PadLayoutGameIdentity.normalizedSerial(game.metadata[.serial])
            return crc.isEmpty ? nil : (crc, serial.isEmpty ? crc : "\(serial)_\(crc)")
        }, uniquingKeysWith: { first, _ in first })
        Task { [self, controller] in
            let read = await controller.work(ps2Text("Import Folder")) { () -> FolderFiles in
                let isScoped = folder.startAccessingSecurityScopedResource()
                defer { if isScoped { folder.stopAccessingSecurityScopedResource() } }
                let files = PS2Files.files(in: folder) { ["pnach", "txt"].contains($0.pathExtension.lowercased()) }
                return Self.sort(files.compactMap { file in PatchStore.text(of: file).map { (file, $0) } }, crc: crc, names: names)
            }
            guard store.isoName == iso else { return }
            var added = 0, skipped = read.skipped
            for (place, part) in read.parts {
                let isAdded = place.file.map { store.add(part.text, toFile: $0, asCheat: place.isCheat) }
                    ?? store.writePatch(text: part.text, forISO: iso, asCheat: place.isCheat, autoEnable: true, source: .local).isSuccess
                if isAdded { added += part.names.count } else { skipped += part.names }
            }
            guard added + skipped.count > 0 else { return controller.tell(ps2Text("No .pnach or .txt cheat files in that folder.")) }
            load(iso, store.launchContext)
            controller.tell(([added > 0 ? "\(ps2Text("Imported")) (\(added))" : nil] + [PS2Files.notAdded(skipped)]).compactMap(\.self).joined(separator: "\n"), isError: added == 0)
            controller.reload()
        }
    }

    /// The file each text belongs in: the open game's own without a name.
    struct Place: Hashable, Sendable {
        let file: String?, isCheat: Bool
    }

    struct FolderFiles: Sendable {
        var parts: [Place: (text: String, names: [String])] = [:]
        var skipped: [String] = []
    }

    /// What was read from a folder, one text for each place, so a file is written and backed up once.
    nonisolated static func sort(_ files: [(url: URL, text: String)], crc: String, names: [String: String]) -> FolderFiles {
        var sorted = FolderFiles()
        for (url, text) in files {
            let name = url.lastPathComponent, named = game(ofFile: url.deletingPathExtension().lastPathComponent)
            let isOwn = named == nil || (!crc.isEmpty && named?.hasSuffix(crc) == true)
            // The app finds a game's file by serial and CRC, so one with only the CRC needs a game to go to.
            let file = isOwn ? nil : named.flatMap { $0.contains("_") ? $0 : names[$0] }
            guard case .valid = PnachParser.parse(text), isOwn || file != nil else {
                // Any text file may lie in a folder; only a patch file is missed.
                if url.pathExtension.lowercased() == "pnach" { sorted.skipped.append(name) }
                continue
            }
            // Cheats are held back in Hardcore; what only changes the picture is no cheat.
            let isPatch = text.contains(/(?i)\[(?:widescreen|no-?interlacing)|gsaspectratio=|gsinterlacemode=/)
            let new = PnachParser.wrappingLegacyPatches(text, header: PatchStore.importLabel(for: url)), place = Place(file: file, isCheat: !isPatch)
            let part = sorted.parts[place]
            sorted.parts[place] = (part.map { PnachParser.merging(existing: $0.text, new: new) } ?? new, (part?.names ?? []) + [name])
        }
        return sorted
    }

    /// "SLUS-20946_2C6BE434" or "2C6BE434" of a file named as the core looks for one; nil for another name.
    nonisolated static func game(ofFile name: String) -> String? {
        name.uppercased().prefixMatch(of: /(?:[A-Z]{4}-[0-9]{5}_)?[0-9A-F]{8}(?![0-9A-Z])/).map { String($0.output) }
    }

    private func importFile(asCheat: Bool, _ iso: String) {
        askForFile(.open(FileImportHandler.pnachContentTypes) { [unowned self] url in
            store.importURLs([url], forISO: iso, asCheat: asCheat)
            tellResult()
            controller.reload()
        })
    }
}
#endif
