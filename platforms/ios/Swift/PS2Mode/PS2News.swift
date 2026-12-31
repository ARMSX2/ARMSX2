// PS2News.swift — What's new and About as PS2 Mode's pages
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Metal
import UIKit

#if !ARMSX2_APP_STORE
/// ARMSX2's releases, newest first, each opening as a page of its notes with their pictures and who it
/// credits. They come from GitHub and are kept for six hours, and longer when GitHub can't be reached.
/// Not in the App Store app: the notes are about every platform's version.
@MainActor
final class PS2News {
    enum Block: Equatable, Sendable {
        case text(String), picture(URL)
    }

    private struct Release: Decodable, Sendable {
        struct Author: Decodable, Sendable { let login: String }

        let tagName: String
        let name: String?, body: String?, publishedAt: String?
        let author: Author?
        let draft: Bool, prerelease: Bool

        var title: String { name.flatMap { $0.isEmpty ? nil : $0 } ?? tagName }
        var day: String { String((publishedAt ?? "").prefix(10)) }
    }

    private struct Item: Sendable {
        let release: Release, blocks: [Block], credited: [String]
    }

    private nonisolated static let source = URL(string: "https://api.github.com/repos/ARMSX2/ARMSX2/releases?per_page=20")!
    private nonisolated static let kept = URL.cachesDirectory.appendingPathComponent("news/releases.json")

    private let controller: PS2Controller
    private var items: [Item] = []
    private var isLoading = false, isOld = false

    init(_ controller: PS2Controller) { self.controller = controller }

    func node() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            // Alone while it loads, so the cursor then starts on the newest release.
            if isLoading, items.isEmpty { return [.line("news.loading", ps2Text("Loading release notes…"), .dim)] }
            var list = items.map(page)
            if items.isEmpty { list.append(.line("news.none", ps2Text("Release notes are unavailable right now."), .dim)) }
            if isOld { list.append(.line("news.old", ps2Text("Showing saved notes. Couldn't reach GitHub."), .dim)) }
            return list + [PS2Node(key: "news.refresh", title: ps2Text("Refresh"), kind: .action { [unowned self] in load(isForced: true) })]
        }
        folder.onOpen = { [unowned self] in if items.isEmpty { load() } }
        return PS2Node(key: "news", title: ps2Text("What's new"), kind: .folder(folder))
    }

    private func page(_ item: Item) -> PS2Node {
        let release = item.release
        let folder = PS2Folder(.text) {
            let head = [release.tagName, release.day, release.author?.login ?? "", release.prerelease ? ps2Text("Pre-release") : ""]
            var lines = [PS2Node.line("news.head", head.filter { !$0.isEmpty }.joined(separator: "  "), .dim)]
            if item.blocks.isEmpty { lines.append(.line("news.empty", ps2Text("No notes for this release."), .dim)) }
            for (index, block) in item.blocks.enumerated() {
                switch block {
                case .text(let text): lines += PS2Node.paragraphs("news.\(index)", text)
                case .picture(let url): lines.append(.picture("news.\(index)", .web(url)))
                }
            }
            if !item.credited.isEmpty {
                lines += [.line("news.credited", ps2Text("Contributors"), .heading), .line("news.names", item.credited.joined(separator: ", "))]
            }
            return lines
        }
        return PS2Node(key: "news:\(release.tagName)", title: release.title, kind: .folder(folder), value: { release.day })
    }

    // MARK: Loading

    private func load(isForced: Bool = false) {
        guard !isLoading else { return }
        isLoading = true
        Task { [weak self] in
            let found = await Task.detached(priority: .userInitiated) { await Self.fetch(isForced: isForced) }.value
            guard let self else { return }
            isLoading = false
            (items, isOld) = (found?.items ?? [], found?.isOld ?? false)
            controller.reload()
        }
    }

    private nonisolated static func fetch(isForced: Bool) async -> (items: [Item], isOld: Bool)? {
        let saved = (try? Data(contentsOf: kept)).flatMap(items)
        let written = (try? FileManager.default.attributesOfItem(atPath: kept.path))?[.modificationDate] as? Date
        if !isForced, let saved, let written, Date().timeIntervalSince(written) < 6 * 60 * 60 { return (saved, false) }
        if let (data, answer) = try? await URLSession.shared.data(for: URLRequest(url: source, timeoutInterval: 20)),
           (answer as? HTTPURLResponse)?.statusCode == 200, let fresh = items(data) {
            try? FileManager.default.createDirectory(at: kept.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? data.write(to: kept, options: .atomic)
            return (fresh, false)
        }
        return saved.map { ($0, true) }
    }

    private nonisolated static func items(_ data: Data) -> [Item]? {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        return (try? decoder.decode([Release].self, from: data))?.filter { !$0.draft }.map {
            Item(release: $0, blocks: blocks($0.body ?? ""), credited: credited($0.body ?? ""))
        }
    }

    // MARK: The notes

    /// The notes with their pictures in reading order. GitHub keeps a pasted picture as an <img> tag;
    /// Markdown's own ![](url) turns up too. Only https pictures are shown.
    nonisolated static func blocks(_ notes: String) -> [Block] {
        var blocks: [Block] = [], from = notes.startIndex
        func add(to end: String.Index) {
            let text = plain(String(notes[from..<end]))
            if !text.isEmpty { blocks.append(.text(text)) }
        }
        for match in notes.matches(of: /(?i)<img\b[^>]*>|!\[[^\]]*\]\((\S+?)(?:\s+"[^"]*")?\)/) {
            add(to: match.range.lowerBound)
            from = match.range.upperBound
            let link = match.output.1 ?? match.output.0.firstMatch(of: /(?i)\bsrc\s*=\s*["']([^"']*)["']/)?.output.1
            if let link, let url = URL(string: String(link)), url.scheme == "https" { blocks.append(.picture(url)) }
        }
        add(to: notes.endIndex)
        return blocks
    }

    /// The Markdown the notes use, as plain text.
    private nonisolated static func plain(_ text: String) -> String {
        text.replacing("\r\n", with: "\n").split(separator: "\n", omittingEmptySubsequences: false).map { line in
            String(line)
                .replacing(/^#{1,6}\s*/, with: "")
                .replacing(/^\s*[-*]\s+/, with: "• ")
                .replacing(/\*\*(.+?)\*\*/) { $0.output.1 }
                .replacing(/`([^`]+)`/) { $0.output.1 }
        }.joined(separator: "\n").trimmingCharacters(in: .whitespacesAndNewlines)
    }

    /// Who the notes thank by @name; not the end of an address or a link.
    nonisolated static func credited(_ notes: String) -> [String] {
        var names: [String] = []
        for match in notes.matches(of: /(^|[^\w@\/])@([A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?)/) {
            let name = String(match.output.2)
            if !names.contains(name) { names.append(name) }
        }
        return names
    }
}
#endif

/// About ARMSX2: this build, this device, the license and the projects' own pages.
@MainActor
enum PS2About {
    private static let facts = DeviceFacts.current()
    private static let gpu = MTLCreateSystemDefaultDevice()?.name ?? "-"

    static func node(_ controller: PS2Controller) -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned controller] in
            [
                page("about.build", ps2Text("Build information")) {
                    [
                        fact("app", ps2Text("App version"), "\(facts.appVersion) (\(facts.appBuild))"),
                        fact("core", ps2Text("Emulator version"), ARMSX2Bridge.appCommit()),
                    ]
                },
                page("about.device", ps2Text("Device information")) {
                    let screen = UIApplication.shared.appScreen, size = screen.nativeBounds.size
                    let memory = (Double(facts.ramMiB) / 1024).formatted(.number.precision(.fractionLength(1)).locale(SettingsStore.shared.numberLocale))
                    return [
                        fact("model", ps2Text("Device"), facts.model),
                        fact("ios", ps2Text("iOS version"), "\(facts.osVersion) (\(facts.osBuild))"),
                        // iOS names the chip only through its GPU: "Apple A17 Pro GPU".
                        fact("chip", ps2Text("Chipset"), gpu.replacing(" GPU", with: "")),
                        fact("gpu", ps2Text("GPU"), gpu),
                        fact("memory", ps2Text("Memory"), "\(memory) GB"),
                        fact("screen", ps2Text("Display"), "\(Int(size.width)) x \(Int(size.height)), \(screen.maximumFramesPerSecond) Hz"),
                    ]
                },
                PS2Node(key: "about.license", title: ps2Text("Licence"), kind: .folder(PS2Folder(.text) {
                    [
                        .line("license.name", ps2Text("GNU General Public License v3"), .heading),
                        .line("license.text", ps2Text("ARMSX2 is free software: you can share and change it under the GNU General Public License, version 3 or later. It comes with no warranty.")),
                        link("license.link", "gnu.org/licenses/gpl-3.0", "https://www.gnu.org/licenses/gpl-3.0.html"),
                    ]
                })),
                PS2Node(key: "about.licenses", title: ps2Text("Licences & Credits"), kind: PS2SettingsHost.kind(.licenses, controller)),
                link("about.pcsx2", ps2Text("PCSX2 project"), "https://github.com/PCSX2/pcsx2"),
                link("about.github", ps2Text("GitHub repository"), "https://github.com/ARMSX2/ARMSX2"),
                link("about.discord", ps2Text("Discord"), TextureCatalogCard.discord.absoluteString),
                link("about.website", ps2Text("Website"), "https://armsx2.net/"),
            ]
        }
        return PS2Node(key: "about", title: ps2Text("About app"), kind: .folder(folder))
    }

    private static func page(_ key: String, _ title: String, _ list: @escaping @MainActor () -> [PS2Node]) -> PS2Node {
        PS2Node(key: key, title: title, kind: .folder(PS2Folder(.rows, children: list)))
    }

    private static func fact(_ key: String, _ title: String, _ value: String) -> PS2Node {
        PS2Node(key: "about.\(key)", title: title, kind: .action {}, value: { value })
    }

    private static func link(_ key: String, _ title: String, _ address: String) -> PS2Node {
        PS2Node(key: key, title: title, kind: .action {
            if let url = URL(string: address) { UIApplication.shared.open(url) }
        })
    }
}
#endif
