// PS2OnlineIcons.swift — save icons from the PS2 Icon Open Database, and whose an icon's shape is
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import CryptoKit
import Foundation

/// Save icons from the PS2 Icon Open Database (ps2iodb.com), for games with no save on the cards and no
/// icon on their disc, and for the Icon Museum. The player gets one, the ones for their games or the whole
/// set, and can remove any of it again. They are kept as they come: index.txt.zst ("SERIAL HASH" lines),
/// catalog.txt.zst ("HASH<tab>title<tab>which save<tab>contributors") and an icons/HASH.zst each. HASH is
/// the start of the SHA-1 of the icon's bytes, so each is checked before it is kept.
@MainActor
final class PS2OnlineIcons {
    struct Entry: Sendable {
        let hash, title, label, contributors: String
        /// One icon can be in the catalog for several saves.
        var key: String { "\(hash)|\(title)|\(label)" }
    }

    typealias Icon = (icon: PS2Icon, sys: PS2IconSys?)
    /// How much of how much has come, in bytes or in icons; the total is -1 when it isn't known.
    typealias OnProgress = @MainActor (_ done: Int, _ total: Int, _ isBytes: Bool) -> Void

    private enum Fetched {
        case got(Data)
        /// Turned away for now, with how long the server asked to wait.
        case busy(TimeInterval?)
        case missing, failed
    }

    @MainActor
    private final class Batch {
        let total: Int
        var todo: [String], arrived: [String] = []
        var missed = 0, allowed = PS2OnlineIcons.workers
        var holdUntil = Date.distantPast

        init(_ hashes: [String]) { (todo, total) = (hashes, hashes.count) }
    }

    static let shared = PS2OnlineIcons()

    private nonisolated static let site = URL(string: "https://icons.ps2ktxpak.net/")!
    /// Serves today's most downloaded icons, and is told which ones the player got.
    private nonisolated static let counter = URL(string: "https://iconstats.ps2ktxpak.net/")!
    private nonisolated static let folder = URL.applicationSupportDirectory.appendingPathComponent("ps2-online-icons", isDirectory: true)
    private nonisolated static let previews = URL.cachesDirectory.appendingPathComponent("ps2-online-previews", isDirectory: true)
    private nonisolated static let indexName = "index.txt.zst", catalogName = "catalog.txt.zst"
    private nonisolated static let mostText = 16 << 20, mostIcon = 4 << 20, sysSize = 964, workers = 8

    /// Every icon the set has, by title; empty until its lists have been fetched once.
    private(set) var catalog: [Entry] = []
    private(set) var installed: Set<String> = []
    /// Today's most downloaded, as the counter last said.
    private(set) var popular: [String] = []
    /// Goes up whenever any of the above is new.
    private(set) var changes = 0
    private var index: [String: String] = [:]

    private init() {
        var folder = Self.folder, values = URLResourceValues()
        // It can all be fetched again.
        values.isExcludedFromBackup = true
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        try? folder.setResourceValues(values)
        Task { await readLists() }
    }

    /// The icon for a game, by hash, on the device or not.
    func hash(for serial: String) -> String? {
        index[serial.uppercased().replacing("_", with: "-").replacing(".", with: "")]
    }

    /// The icon for a game when it is on the device.
    func installedHash(for serial: String) -> String? {
        hash(for: serial).flatMap { installed.contains($0) ? $0 : nil }
    }

    // MARK: On the device

    /// An icon on the device. Reads the disk: never on the main thread.
    nonisolated static func read(_ hash: String) -> Icon? {
        (try? Data(contentsOf: file(hash))).flatMap { ARMSX2Zstd.decompress($0, limit: mostIcon) }.flatMap { icon([UInt8]($0)) }
    }

    func readLists() async {
        (catalog, index, installed) = await Task.detached(priority: .userInitiated) {
            (Self.readCatalog(), Self.readIndex(), Self.readInstalled())
        }.value
        changes += 1
    }

    func remove(_ hash: String) {
        try? FileManager.default.removeItem(at: Self.file(hash))
        installed.remove(hash)
        changes += 1
    }

    func removeAll() async {
        installed = await Task.detached(priority: .userInitiated) {
            try? FileManager.default.removeItem(at: Self.file("").deletingLastPathComponent())
            return Self.readInstalled()
        }.value
        changes += 1
    }

    private nonisolated static func file(_ hash: String) -> URL { folder.appendingPathComponent("icons/\(hash).zst") }

    private nonisolated static func preview(of hash: String) -> URL { previews.appendingPathComponent("\(hash).zst") }

    private nonisolated static func readInstalled() -> Set<String> {
        let names = try? FileManager.default.contentsOfDirectory(atPath: file("").deletingLastPathComponent().path)
        return Set((names ?? []).filter { $0.hasSuffix(".zst") }.map { String($0.dropLast(4)) }.filter(isHash))
    }

    private nonisolated static func lines(_ name: String) -> [Substring] {
        guard let packed = try? Data(contentsOf: folder.appendingPathComponent(name)),
              let text = ARMSX2Zstd.decompress(packed, limit: mostText) else { return [] }
        return String(decoding: text, as: UTF8.self).split(whereSeparator: \.isNewline)
    }

    private nonisolated static func readIndex() -> [String: String] {
        var out: [String: String] = [:]
        for line in lines(indexName) where !line.hasPrefix("#") {
            let parts = line.split(separator: " ")
            if parts.count == 2, isHash(parts[1]) { out[parts[0].uppercased()] = String(parts[1]) }
        }
        return out
    }

    private nonisolated static func readCatalog() -> [Entry] {
        var seen: Set<String> = []
        return lines(catalogName).compactMap { line -> Entry? in
            let parts = line.split(separator: "\t", omittingEmptySubsequences: false).map(String.init)
            guard parts.count >= 2, isHash(parts[0]) else { return nil }
            let entry = Entry(hash: parts[0], title: parts[1], label: parts.count > 2 ? parts[2] : "", contributors: parts.count > 3 ? parts[3] : "")
            return seen.insert(entry.key).inserted ? entry : nil
        }.sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
    }

    private nonisolated static func isHash(_ text: some StringProtocol) -> Bool {
        text.utf8.count == 16 && text.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) }
    }

    /// An icon.sys, then the icon.
    private nonisolated static func icon(_ bytes: [UInt8]) -> Icon? {
        guard let sys = PS2IconSys(bytes), let icon = PS2Icon(Array(bytes.dropFirst(sysSize))) else { return nil }
        return (icon, sys)
    }

    /// Unpacked, if it is what `hash` says it is.
    private nonisolated static func checked(_ packed: Data, _ hash: String) -> [UInt8]? {
        guard let bytes = ARMSX2Zstd.decompress(packed, limit: mostIcon).map({ [UInt8]($0) }),
              Insecure.SHA1.hash(data: bytes).start == hash, bytes.count > sysSize, PS2IconSys(bytes) != nil else { return nil }
        return bytes
    }

    private nonisolated static func write(_ data: Data, to file: URL) -> Bool {
        try? FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
        return (try? data.write(to: file, options: .atomic)) != nil
    }

    private nonisolated static func keep(_ packed: Data, _ hash: String) async -> Bool {
        checked(packed, hash) != nil && write(packed, to: file(hash))
    }

    // MARK: From the server

    /// Fetches the index and the catalog if they changed; without a connection the last ones stay.
    func sync() async {
        var isNew = catalog.isEmpty
        for name in [Self.indexName, Self.catalogName] {
            if await Self.fetchList(name) { isNew = true }
        }
        if isNew { await readLists() }
    }

    func readPopular() async {
        guard let (data, answer) = await Self.ask(Self.request(Self.counter.appendingPathComponent("popular"))),
              answer.statusCode == 200, data.count <= 64 << 10 else { return }
        var seen: Set<String> = []
        popular = String(decoding: data, as: UTF8.self).split(whereSeparator: \.isNewline)
            .compactMap { $0.split(separator: " ").first.map(String.init) }
            .filter { Self.isHash($0) && seen.insert($0).inserted }.prefix(6).map(\.self)
        changes += 1
    }

    /// An icon to look at, on the device or not; one fetched for this goes in the caches.
    nonisolated static func preview(_ hash: String) async -> Icon? {
        if let kept = read(hash) { return kept }
        if let bytes = (try? Data(contentsOf: preview(of: hash))).flatMap({ checked($0, hash) }) { return icon(bytes) }
        guard case .got(let packed) = await fetch(hash), let bytes = checked(packed, hash) else { return nil }
        _ = write(packed, to: preview(of: hash))
        return icon(bytes)
    }

    /// Gets the whole set as one file, each icon kept as it arrives, or icon by icon when the server has
    /// not got that file. Nil when it went well or was stopped, else why not.
    func installAll(_ onProgress: @escaping OnProgress) async -> String? {
        var request = Self.request(Self.site.appendingPathComponent("memcard-icons.zip"))
        // Else the length it gives may not be the file's.
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        let unreachable = ps2Text("can't reach the icon server")
        guard let (bytes, answer) = try? await URLSession.shared.bytes(for: request),
              let status = (answer as? HTTPURLResponse)?.statusCode else { return Task.isCancelled ? nil : unreachable }
        guard status == 200 else {
            bytes.task.cancel()
            guard [403, 404].contains(status) else { return ps2Text("the icon server said %d", status) }
            await sync()
            return catalog.isEmpty ? unreachable : await install(catalog.map(\.hash), isPicked: false, onProgress)
        }
        var failure: String?
        do {
            let icons = try await Self.unpack(bytes, total: Int(answer.expectedContentLength), onProgress)
            if icons == 0 { failure = ps2Text("the download had no icons") }
        } catch {
            failure = unreachable
        }
        await readLists()
        return Task.isCancelled ? nil : failure
    }

    /// Gets the icons not on the device yet, a few at a time. The ones the player `isPicked` count toward
    /// Popular Today. Nil when it went well or was stopped, else why not.
    func install(_ hashes: [String], isPicked: Bool = true, _ onProgress: @escaping OnProgress) async -> String? {
        let batch = Batch(Array(Set(hashes).subtracting(installed)))
        guard batch.total > 0 else { return nil }
        onProgress(0, batch.total, false)
        await withTaskGroup(of: Void.self) { group in
            for worker in 1...Self.workers {
                group.addTask { await self.work(worker, batch, onProgress) }
            }
        }
        installed.formUnion(batch.arrived)
        changes += 1
        guard !Task.isCancelled else { return nil }
        let arrived = batch.arrived
        if isPicked, !arrived.isEmpty { Task { await Self.report(arrived) } }
        if batch.missed == batch.total { return ps2Text("can't reach the icon server") }
        return batch.missed > 0 ? ps2Text("%d icons didn't download", batch.missed) : nil
    }

    /// Takes icons off the batch until it is empty. When the server turns one away they all wait as long
    /// as it asks, fewer ask at once from then on, and the icon is asked for again.
    private func work(_ worker: Int, _ batch: Batch, _ onProgress: OnProgress) async {
        while worker <= batch.allowed, !Task.isCancelled, let hash = batch.todo.popLast() {
            var isKept = await Self.takePreview(hash), refusals = 0, failures = 0
            asking: while !isKept, !Task.isCancelled {
                let wait = batch.holdUntil.timeIntervalSinceNow
                if wait > 0 { try? await Task.sleep(for: .seconds(wait)) }
                switch await Self.fetch(hash) {
                case .got(let packed):
                    isKept = await Self.keep(packed, hash)
                    break asking
                case .busy(let pause):
                    refusals += 1
                    guard refusals <= 8 else { break asking }
                    batch.holdUntil = max(batch.holdUntil, Date(timeIntervalSinceNow: pause ?? Double(1 << min(refusals - 1, 5))))
                    batch.allowed = max(2, batch.allowed / 2)
                case .failed:
                    failures += 1
                    guard failures < 2 else { break asking }
                    try? await Task.sleep(for: .seconds(1))
                case .missing: break asking
                }
            }
            if isKept { batch.arrived.append(hash) } else if !Task.isCancelled { batch.missed += 1 }
            onProgress(batch.arrived.count + batch.missed, batch.total, false)
        }
    }

    private nonisolated static func takePreview(_ hash: String) async -> Bool {
        guard let packed = try? Data(contentsOf: preview(of: hash)), await keep(packed, hash) else { return false }
        try? FileManager.default.removeItem(at: preview(of: hash))
        return true
    }

    /// Keeps the icons of the zip as it comes in, and says how many. Its files are packed already, so the
    /// zip only holds them one after the other, each behind its name and size.
    private nonisolated static func unpack(_ bytes: URLSession.AsyncBytes, total: Int, _ onProgress: OnProgress) async throws -> Int {
        let header = 30
        var icons = 0, done = 0, wanted = header, part: [UInt8] = []
        for try await byte in bytes {
            part.append(byte)
            done += 1
            if done % (512 << 10) == 0 { await onProgress(done, total, true) }
            guard part.count == wanted else { continue }
            let nameEnd = header + PS2Bios.u16(part, 26), start = nameEnd + PS2Bios.u16(part, 28), size = PS2Bios.u32(part, 18)
            if wanted == header {
                // Anything else is the list at the zip's end, or not packed as expected.
                guard part.starts(with: [0x50, 0x4B, 3, 4]), PS2Bios.u16(part, 6) & 8 == 0, PS2Bios.u16(part, 8) == 0,
                      nameEnd > header, size <= mostText else { break }
                wanted = start + size
                continue
            }
            let name = String(decoding: part[header..<nameEnd], as: UTF8.self)
            if let hash = name.wholeMatch(of: /memcard-icons\/icons\/([0-9a-f]{16})\.zst/)?.1, await keep(Data(part[start...]), String(hash)) {
                icons += 1
            }
            part.removeAll(keepingCapacity: true)
            wanted = header
        }
        return icons
    }

    private nonisolated static func request(_ url: URL) -> URLRequest {
        URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 30)
    }

    private nonisolated static func ask(_ request: URLRequest) async -> (Data, HTTPURLResponse)? {
        guard let (data, answer) = try? await URLSession.shared.data(for: request), let http = answer as? HTTPURLResponse else { return nil }
        return (data, http)
    }

    private nonisolated static func fetch(_ hash: String) async -> Fetched {
        guard let (data, answer) = await ask(request(site.appendingPathComponent("icons/\(hash).zst"))) else { return .failed }
        switch answer.statusCode {
        case 200: return .got(data)
        case 429, 503:
            return .busy(answer.value(forHTTPHeaderField: "Retry-After").flatMap { Int($0) }.map { TimeInterval(min(max($0, 0), 60)) })
        default: return .missing
        }
    }

    private nonisolated static func fetchList(_ name: String) async -> Bool {
        let file = folder.appendingPathComponent(name), tagKey = "ps2.onlineIcons.etag.\(name)"
        var request = Self.request(site.appendingPathComponent(name))
        if FileManager.default.fileExists(atPath: file.path), let tag = UserDefaults.standard.string(forKey: tagKey) {
            request.setValue(tag, forHTTPHeaderField: "If-None-Match")
        }
        guard let (data, answer) = await ask(request), answer.statusCode == 200,
              ARMSX2Zstd.decompress(data, limit: mostText) != nil, write(data, to: file) else { return false }
        UserDefaults.standard.set(answer.value(forHTTPHeaderField: "ETag"), forKey: tagKey)
        return true
    }

    /// Tells the counter which icons the player got: their hashes, nothing else. The App Store app tells
    /// it nothing.
    private nonisolated static func report(_ hashes: [String]) async {
#if !ARMSX2_APP_STORE
        var request = Self.request(counter.appendingPathComponent("hit"))
        request.httpMethod = "POST"
        request.setValue("text/plain; charset=utf-8", forHTTPHeaderField: "Content-Type")
        request.httpBody = Data(hashes.prefix(100).joined(separator: "\n").utf8)
        _ = await ask(request)
#endif
    }
}

/// Which titles a save icon's shape belongs to, going by the online set. A disc can carry another game's
/// icon beside its own (a studio's earlier game, left in the files), even a bigger one, so the disc search
/// asks here first. The list is Android's icon_shapes.txt: a line a title, its serials and then the shapes
/// of its icons.
struct PS2IconShapes: Sendable {
    enum Verdict { case own, otherGame, unknown }

    /// Nil when the app has no list.
    static let bundled = Bundle.main.url(forResource: "icon_shapes", withExtension: "txt")
        .flatMap { try? String(contentsOf: $0, encoding: .utf8) }.map { PS2IconShapes($0) }

    private var titleOf: [String: Int] = [:], titlesOf: [String: Set<Int>] = [:]

    private init(_ text: String) {
        for (title, line) in text.split(whereSeparator: \.isNewline).enumerated() where !line.hasPrefix("#") {
            let parts = line.split(separator: " ")
            // "-" is a title with no serial.
            for serial in parts[0].split(separator: ",") where serial != "-" { titleOf[serial.uppercased()] = title }
            for shape in parts.dropFirst() { titlesOf[String(shape), default: []].insert(title) }
        }
    }

    /// A shape several other titles share is not known: a stock model, maybe this game's too.
    func judge(_ icon: [UInt8], for serial: String) -> Verdict {
        guard let title = titleOf[serial.uppercased()], let titles = Self.shape(icon).flatMap({ titlesOf[$0] }) else { return .unknown }
        return titles.contains(title) ? .own : titles.count == 1 ? .otherGame : .unknown
    }

    /// The vertex count and where each vertex of the first shape is, hashed as build_shapes.py does. Not the
    /// texture, which the online set's copies have been through a PNG with.
    private static func shape(_ icon: [UInt8]) -> String? {
        let count = PS2Bios.u32(icon, 16), shapes = PS2Bios.u32(icon, 4), stride = shapes * 8 + 16
        guard icon.count >= 20, PS2Bios.u32(icon, 0) == 0x10000, (1...64).contains(shapes), (3...60_000).contains(count),
              20 + count * stride <= icon.count else { return nil }
        var hash = Insecure.SHA1()
        hash.update(data: icon[16..<20])
        for vertex in 0..<count { hash.update(data: icon[(20 + vertex * stride)..<(26 + vertex * stride)]) }
        return hash.finalize().start
    }
}

private extension Insecure.SHA1Digest {
    /// Its first 8 bytes, in hex.
    var start: String { prefix(8).map { String(format: "%02x", $0) }.joined() }
}
#endif
