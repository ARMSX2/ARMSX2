// PS2Shaders.swift — RetroArch shaders in PS2 Mode: the presets on the device, their parameters and the downloads
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import UniformTypeIdentifiers

/// The presets on the device, a folder read as it opens: packs hold thousands of files. The game's
/// shader and the DVD player's are both chosen here.
@MainActor
final class PS2ShaderPresets {
    private let controller: PS2Controller
    private var listings: [URL?: (folder: ShaderPresetFolder?, found: ShaderPresetListing)] = [:]

    init(_ controller: PS2Controller) { self.controller = controller }

    /// `choose` gets the preset's token, or nothing for None, and the lists close.
    func folder(_ active: @escaping @MainActor () -> String, choose: @escaping @MainActor (String) -> Void) -> PS2Folder {
        var depth = 0
        func pick(_ token: String) {
            choose(token)
            controller.close(to: depth)
        }
        func item(_ key: String, _ title: String, _ token: String, _ options: [PS2Option] = []) -> PS2Node {
            PS2Node(key: key, title: title, kind: .action { pick(token) },
                    value: { active() == token ? ps2Text("Active") : nil }, options: options)
        }
        func delete(_ name: String, _ url: URL?) -> [PS2Option] {
            guard let url else { return [] }
            return [PS2Option(title: ps2Text("Delete")) { [self] in
                let note = url.hasDirectoryPath ? "\n\(ps2Text("Presets saved from it stop working."))" : ""
                controller.ask(ps2Text("Delete %@?", name) + note) { [self] in
                    Task {
                        let failure = await controller.work(ps2Text("Removing...")) { () -> String? in
                            do { try FileManager.default.removeItem(at: url) } catch { return error.localizedDescription }
                            return nil
                        }
                        if !active().isEmpty, ShaderPresetLibrary.resolve(active()) == nil { choose("") }
                        // Every folder on the way here is still open under this one.
                        let open = listings.values.map(\.folder)
                        listings = [:]
                        open.forEach(read)
                        if let failure { controller.tell(failure) }
                    }
                }
            }]
        }
        func rows(_ folder: ShaderPresetFolder?) -> [PS2Node] {
            guard let listing = listings[folder?.url]?.found else { return [.line("shader.scanning", ps2Text("Scanning for presets…"), .dim)] }
            return listing.folders.map { inner in
                let list = PS2Folder(.rows) { rows(inner) }
                list.onOpen = { [self] in read(inner) }
                return PS2Node(key: "shaders:\(inner.url.path)", title: inner.name, kind: .folder(list),
                               options: folder == nil ? delete(inner.name, ShaderPresetLibrary.deletableURL(for: inner)) : [])
            } + listing.presets.map { preset in
                item("shader:\(preset.token)", preset.name, preset.token,
                     delete(preset.name, ShaderPresetLibrary.deletableURL(for: preset)))
            }
        }
        let list = PS2Folder(.rows) { [item("shader.none", ps2Text("None"), "")] + rows(nil) }
        list.onOpen = { [self] in
            (depth, listings) = (controller.levels.count, [:])
            read(nil)
        }
        return list
    }

    private func read(_ folder: ShaderPresetFolder?) {
        guard listings[folder?.url] == nil else { return }
        Task {
            listings[folder?.url] = (folder, await Task.detached(priority: .userInitiated) {
                folder.map { ShaderPresetLibrary.listing(at: $0) } ?? ShaderPresetLibrary.scan()
            }.value)
            if !controller.isBusy { controller.reload() }
        }
    }
}

/// The preset for every game or for one, its parameters, the app's catalog and the packs a player
/// brings. Layers put over each other are only on the app's own page.
@MainActor
final class PS2Shaders {
    /// Whose shader it is: where its preset is read and where a chosen one goes.
    struct Target {
        let preset: @MainActor () -> String
        let choose: @MainActor (String) -> Void
    }

    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private let presets: PS2ShaderPresets
    private let params = ShaderParams(), catalog = ShaderCatalog()
    private lazy var installer = ShaderCatalogInstaller()
    private var query = ""

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
        presets = PS2ShaderPresets(controller)
    }

    private static func action(_ key: String, _ title: String, value: String? = nil, _ action: @escaping @MainActor () -> Void) -> PS2Node {
        PS2Node(key: key, title: title, kind: .action(action), value: { value })
    }

    /// Every game's.
    func node() -> PS2Node {
        let settings = SettingsStore.shared
        let target = Target(preset: { settings.shaderChainPresetRef }) { token in
            if !token.isEmpty { settings.shaderChainEnabled = true }
            settings.shaderChainPresetRef = token
            ARMSX2Bridge.retryShaderChain()
        }
        let folder = PS2Folder(.rows) { [unowned self] in
            [PS2Patches.toggle("shaders.on", ps2Text("Shaders"), \.shaderChainEnabled,
                               ps2Text("Filters like CRT scanlines or LCD grids, drawn over the game. The first frame can stutter while one loads."))]
                + (settings.shaderChainEnabled ? chosen(target) : []) + more(target)
        }
        folder.tools = { [PS2SettingsHost.inAppSettings(.shaders)] }
        return PS2Node(key: "shaders", title: ps2Text("Shaders"), kind: .folder(folder))
    }

    /// The preset in use, and its parameters.
    func chosen(_ target: Target) -> [PS2Node] {
        let token = target.preset(), name = ShaderPresetLibrary.displayName(for: token) ?? ps2Text("None")
        let preset = PS2Node(key: "shaders.preset", title: ps2Text("Preset"), kind: .folder(presets.folder(target.preset, choose: target.choose)),
                             value: { name })
        guard !token.isEmpty else { return [preset] }
        let changed = ShaderParams.stored()[token]?.count ?? 0
        return [preset, PS2Node(key: "shaders.parameters", title: ps2Text("Parameters"), kind: .folder(parameters(target)),
                                value: { changed > 0 ? ps2Text("%d changed", changed) : nil })]
    }

    /// The catalog, and the packs a player brings.
    func more(_ target: Target) -> [PS2Node] { [downloads(target), install()] }

    // MARK: Parameters

    private func parameters(_ target: Target) -> PS2Folder {
        let folder = PS2Folder(.rows) { [unowned self] in
            var list = [
                Self.action("shader.reset", ps2Text("Reset All Parameters")) { [unowned self] in
                    guard params.hasOverrides else { return controller.onSound(.error) }
                    controller.ask("\(ps2Text("Reset Shader Parameters?"))\n\(ps2Text("This restores every parameter exposed by the current shader preset."))") { [unowned self] in
                        params.resetAll()
                    }
                },
                Self.action("shader.save", ps2Text("Save as New Preset")) { [unowned self] in
                    guard !params.params.isEmpty else { return controller.onSound(.error) }
                    controller.type(ps2Text("Save as New Preset"), ShaderPresetLibrary.displayName(for: target.preset()) ?? "") { [unowned self] in
                        save($0, target)
                    }
                },
            ]
            if let failure = params.loadFailure { list.append(.line("shader.failure", Self.text(failure), .dim)) }
            if params.isLoading {
                list.append(.line("shader.reading", ps2Text("Reading parameters..."), .dim))
            } else if params.loadFailure == nil, !params.params.contains(where: \.isAdjustable) {
                list.append(.line("shader.empty", ps2Text("No adjustable parameters"), .dim))
            }
            return list + params.params.map(row)
        }
        folder.onOpen = { [unowned self] in
            Task {
                await params.load(token: target.preset())
                if !controller.isBusy { controller.reload() }
            }
        }
        return folder
    }

    private func row(_ param: ShaderParam) -> PS2Node {
        let label = param.label.trimmingCharacters(in: CharacterSet(charactersIn: ": "))
        // The captions packs put between them.
        guard param.isAdjustable else { return .line("shader.caption.\(param.name)", label, .dim) }
        let format: @MainActor (Double) -> String = { String(format: "%.\(param.decimals)f", $0) }
        return PS2Node(
            key: "shader.param.\(param.name)", title: label,
            kind: .setting(.range(
                Double(param.minimum)...Double(param.maximum), step: Double(param.increment),
                get: { [unowned self] in Double(params.value(for: param)) },
                set: { [unowned self] in params.setValue(Float($0), for: param) }, format: format
            )),
            value: { [unowned self] in format(Double(params.value(for: param))) },
            options: [
                .typedValue(label, format(Double(params.value(for: param))), controller) { [unowned self] in
                    if let value = Float($0.replacing(",", with: ".")) { params.setValue(value, for: param) }
                },
                PS2Option(title: ps2Text("Reset")) { [unowned self] in params.reset(param) },
            ]
        )
    }

    private func save(_ name: String, _ target: Target) {
        Task {
            guard let token = await params.save(as: name) else {
                return controller.tell(ps2Text(params.errorText ?? "Not saved"))
            }
            target.choose(token)
            await params.load(token: token)
            controller.reload()
        }
    }

    private static func text(_ failure: ShaderPresetFailure) -> String {
        switch failure {
        case .needsBasePack: ps2Text("It needs RetroArch Slang Shaders.")
        case .needsReimport: ps2Text("It needs its shader pack installed again.")
        case .missing(let file): ps2Text("It can't load because %@ is missing or broken.", file)
        }
    }

    // MARK: The catalog

    private func downloads(_ target: Target) -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            var list: [PS2Node] = []
            if let error = catalog.lastError { list.append(.line("shaders.error", ps2Text(error), .dim)) }
            guard !catalog.entries.isEmpty else {
                return catalog.isLoading || list.isEmpty ? [.line("shaders.loading", ps2Text("Loading catalogue…"), .dim)] : list
            }
            guard query.isEmpty else {
                let found = catalog.entries.filter { $0.name.localizedStandardContains(query) || $0.category.localizedStandardContains(query) }
                return list + (found.isEmpty ? [.line("shaders.noMatch", ps2Text("Nothing here matches that search."), .dim)] : found.map { row($0, target) })
            }
            return list + Dictionary(grouping: catalog.entries, by: \.category)
                .sorted { $0.key.localizedStandardCompare($1.key) == .orderedAscending }
                .map { category, entries in
                    PS2Node(key: "shaders.category:\(category)", title: category,
                            kind: .folder(PS2Folder(.rows) { [unowned self] in entries.map { row($0, target) } }), value: { "\(entries.count)" })
                }
        }
        folder.onOpen = { [unowned self] in
            installer.refreshInstalled()
            load()
        }
        folder.tools = { [unowned self] in
            [
                PS2Option(title: ps2Text("Search shaders")) { [unowned self] in
                    controller.type(ps2Text("Search shaders"), query) { [unowned self] in query = $0 }
                },
                PS2Option(title: ps2Text("Refresh")) { [unowned self] in load(force: true) },
            ]
        }
        return PS2Node(key: "shaders.download", title: ps2Text("Download Shaders"), kind: .folder(folder))
    }

    private func load(force: Bool = false) {
        Task {
            await catalog.load(force: force)
            if !controller.isBusy { controller.reload() }
        }
    }

    /// Cross gets it, or uses the one installed.
    private func row(_ entry: ShaderCatalogEntry, _ target: Target) -> PS2Node {
        let token = installer.presetToken(for: entry), size = PS2Files.size(entry.zip.bytes)
        return PS2Node(key: "shaders.entry:\(entry.id)", title: entry.name,
                       kind: .action { [unowned self] in
                           if let token { target.choose(token) } else { download(entry, target) }
                       },
                       value: { token.map { target.preset() == $0 ? ps2Text("Active") : ps2Text("Installed") } ?? size })
    }

    private func download(_ entry: ShaderCatalogEntry, _ target: Target) {
        Task {
            let bar = controller.startProgress(ps2Text("Installing..."))
            await installer.install(entry, pin: catalog.pin)
            controller.finish(bar)
            controller.reload()
            if let error = installer.errors[entry.id] { return controller.tell(ps2Text(error)) }
            guard let token = installer.presetToken(for: entry) else { return controller.tell(ps2Text("Not saved")) }
            target.choose(token)
            controller.reload()
        }
    }

    // MARK: Packs of the player's own

    private func install() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            [
                Self.action("shaders.zip", ps2Text("From a Zip Archive")) { [unowned self] in
                    askForFile(.open([.zip]) { [unowned self] url in take { await $0.install(archiveAt: url) } })
                },
                Self.action("shaders.folder", ps2Text("From a Folder")) { [unowned self] in
                    askForFile(.open([.folder]) { [unowned self] url in take { await $0.install(folderAt: url) } })
                },
                Self.action("shaders.base", ps2Text("Get Base Shader Pack"), value: ps2Text(
                    ShaderPresetLibrary.hasBasePack ? "Installed" : PS2Files.size(Int(ShaderPackImporter.basePackBytes)))) { [unowned self] in
                    take("Downloading RetroArch Slang Shaders...") {
                        await $0.installBasePack()
                        ARMSX2Bridge.retryShaderChain()
                        return nil
                    }
                },
            ]
        }
        return PS2Node(key: "shaders.install", title: ps2Text("Install Shader Pack"), kind: .folder(folder))
    }

    private func take(_ message: String = "Installing...", _ work: @escaping @MainActor (ShaderPackImporter) async -> String?) {
        Task {
            // Anew, so what it has to say is about this pack.
            let importer = ShaderPackImporter(), bar = controller.startProgress(ps2Text(message))
            _ = await work(importer)
            controller.finish(bar)
            controller.reload()
            if let error = importer.errors.values.first { return controller.tell(ps2Text(error)) }
            guard let name = importer.installedName else { return }
            let done = name == ShaderPresetLibrary.basePackFolderName ? ps2Text("RetroArch Slang Shaders are installed.")
                : ps2Text("Installed %@. Pick a preset from it under Preset.", name)
            controller.tell([done, importer.installProblem.map(Self.text)].compactMap(\.self).joined(separator: "\n"), isError: false)
        }
    }
}
#endif
