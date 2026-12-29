// PS2Media.swift — the songs and videos the CD Player and DVD player play
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation
import CryptoKit
import ImageIO
import UIKit
import UniformTypeIdentifiers

/// What the CD Player and the DVD player play, and where it comes from: the music and videos folders in
/// ARMSX2's documents (where Import copies to, and which the Files app shows) and the folders added with
/// Add Folder, played where they are.
enum PS2Media: String, CaseIterable, Sendable {
    case music, videos

    /// A file found. Only one in ARMSX2's own folder is Delete's to remove: an added folder's files are
    /// the user's own.
    struct File: Sendable, Equatable {
        let url: URL
        let isOwn: Bool
        /// From a song's tags, once its CD's tracks have been read.
        var title: String?
        var number = 0

        /// The same after an app update, which moves the app's folder.
        var key: String { PS2Media.key(url) }
        var name: String { url.deletingPathExtension().lastPathComponent }
        /// A song's own title, else its file name without a leading track number.
        var songTitle: String {
            if let title { return title }
            let rest = name.replacing(/^\d{1,3}\s*[-._)]?\s+/, with: "")
            return rest.isEmpty ? name : rest
        }
    }

    enum Cover: Sendable, Equatable {
        case file(URL), chosen(URL), song(URL)

        var url: URL { switch self { case .file(let url), .chosen(let url), .song(let url): url } }
    }

    /// A CD: the songs of one folder.
    struct Album: Sendable, Equatable {
        let key, title: String
        let files: [File]
        let cover: Cover?

        var isOwn: Bool { !files.isEmpty && files.allSatisfy(\.isOwn) }
    }

    // MARK: What it plays

    private static let songTypes = ["mp3", "m4a", "m4b", "aac", "flac", "wav", "aif", "aiff", "aifc", "caf", "ogg", "oga", "opus", "3gp", "amr", "awb", "wma", "mka", "weba"]
    private static let videoTypes = ["mp4", "m4v", "mov", "3gp", "3g2", "ts", "m2ts", "mts", "mpg", "mpeg", "mkv", "webm", "avi", "divx", "xvid", "wmv", "asf", "vob"]
    private static let coverTypes: Set = ["jpg", "jpeg", "png", "webp", "bmp"]

    /// The formats this version of iOS reads, of those people have.
    private static let playable: [PS2Media: [String]] = {
        let read = Set(AVURLAsset.audiovisualTypes().map(\.rawValue))
        func plays(_ type: String, _ kind: UTType) -> Bool { UTType(filenameExtension: type, conformingTo: kind).map { read.contains($0.identifier) } ?? false }
        return [.music: songTypes.filter { plays($0, .audio) || plays($0, .audiovisualContent) },
                .videos: videoTypes.filter { plays($0, .audiovisualContent) }]
    }()

    /// With FFmpeg in the build, all of them.
    var types: [String] {
        (ARMSX2Media.isAvailable ? self == .music ? Self.songTypes : Self.videoTypes : Self.playable[self] ?? []) + (self == .music ? PS2Midi.types : [])
    }
    /// Whether iOS's own players know its format. AVI they open, but show few of the pictures found in one.
    func systemPlays(_ url: URL) -> Bool {
        let type = url.pathExtension.lowercased()
        return Self.playable[self]?.contains(type) == true && !(type == "avi" && ARMSX2Media.isAvailable)
    }
    func plays(_ url: URL) -> Bool { types.contains(url.pathExtension.lowercased()) }
    var pickerTypes: [UTType] {
        Array(Set(types.compactMap { UTType(filenameExtension: $0) })) + [self == .music ? .audio : .movie]
    }

    // MARK: The folders

    /// ARMSX2's own, made when it is first looked for.
    var directory: URL {
        let url = URL.documentsDirectory.appendingPathComponent(rawValue, isDirectory: true)
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    private var foldersKey: String { "ps2.media.\(rawValue)" }
    /// Nil for one that is gone; access to the others is kept while the app runs.
    @MainActor private static var opened: [Data: URL?] = [:]

    /// The added folders, with no place for one that can't be reached.
    @MainActor var folders: [(bookmark: Data, url: URL?, name: String)] {
        (UserDefaults.standard.array(forKey: foldersKey) as? [Data] ?? []).map { bookmark in
            let url: URL?
            if let known = Self.opened[bookmark] {
                url = known
            } else {
                var isStale = false
                url = try? URL(resolvingBookmarkData: bookmark, bookmarkDataIsStale: &isStale)
                _ = url?.startAccessingSecurityScopedResource()
                Self.opened[bookmark] = .some(url)
            }
            let name = url?.lastPathComponent ?? URL.resourceValues(forKeys: [.nameKey], fromBookmarkData: bookmark)?.name
            return (bookmark, url, name ?? "?")
        }
    }

    /// The added folders to look in now, those that were gone looked for again.
    @MainActor func reachable() -> [URL] {
        Self.opened = Self.opened.filter { $0.value != nil }
        return folders.compactMap(\.url)
    }

    /// False when the folder can't be kept.
    @MainActor func addFolder(_ url: URL) -> Bool {
        if folders.contains(where: { $0.url?.standardizedFileURL == url.standardizedFileURL }) { return true }
        let isAccessed = url.startAccessingSecurityScopedResource()
        guard let bookmark = try? url.bookmarkData() else {
            if isAccessed { url.stopAccessingSecurityScopedResource() }
            return false
        }
        Self.opened[bookmark] = url
        UserDefaults.standard.set((UserDefaults.standard.array(forKey: foldersKey) as? [Data] ?? []) + [bookmark], forKey: foldersKey)
        return true
    }

    @MainActor func removeFolder(_ bookmark: Data) {
        UserDefaults.standard.set((UserDefaults.standard.array(forKey: foldersKey) as? [Data] ?? []).filter { $0 != bookmark }, forKey: foldersKey)
        Self.opened.removeValue(forKey: bookmark)??.stopAccessingSecurityScopedResource()
    }

    static func key(_ url: URL) -> String {
        let path = url.standardizedFileURL.path, home = URL.documentsDirectory.standardizedFileURL.path + "/"
        return path.hasPrefix(home) ? String(path.dropFirst(home.count)) : path
    }

    // MARK: Finding files

    /// Every file it plays, in its own folder and the added ones. ARMSX2's own folder first: a file it
    /// holds is Import's copy, even inside an added folder.
    func files(_ added: [URL]) -> [File] {
        var seen = Set<String>()
        return (walk(directory, isOwn: true) + added.flatMap { walk($0, isOwn: false) }).filter { seen.insert($0.key).inserted }
    }

    private func walk(_ folder: URL, isOwn: Bool, depth: Int = 0) -> [File] {
        guard depth <= 6, let inside = try? FileManager.default.contentsOfDirectory(
            at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: .skipsHiddenFiles) else { return [] }
        return inside.sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }.flatMap { url in
            if (try? url.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true { return walk(url, isOwn: isOwn, depth: depth + 1) }
            return plays(url) ? [File(url: url, isOwn: isOwn)] : []
        }
    }

    /// The music as CDs, one for each folder, by their names; their tracks still unordered.
    static func albums(_ added: [URL]) -> [Album] {
        Dictionary(grouping: Self.music.files(added)) { $0.url.deletingLastPathComponent() }.map { folder, files in
            Album(key: key(folder), title: folder.lastPathComponent, files: files, cover: cover(of: folder, files))
        }.sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
    }

    /// A CD's songs by their tags' track numbers, then their names.
    static func tracks(_ album: Album) -> [File] {
        album.files.map { file in
            var file = file
            var tags: [String?] = []
            withAudioFile(file.url) { audio in
                let info = property(audio, kAudioFilePropertyInfoDictionary) as? [String: Any]
                tags = [info?[kAFInfoDictionary_Title] as? String, info?[kAFInfoDictionary_TrackNumber] as? String]
            }
            if tags.isEmpty { tags = ARMSX2Media.tags(of: file.url.path) ?? [nil, nil] }
            let title = tags[0]?.trimmingCharacters(in: .whitespacesAndNewlines)
            file.title = title?.isEmpty == false ? title : nil
            // "3/12" is the third of twelve.
            file.number = tags[1].flatMap { Int($0.prefix { $0.isNumber }) } ?? 0
            return file
        }.sorted { a, b in
            let (x, y) = (a.number > 0 ? a.number : .max, b.number > 0 ? b.number : .max)
            return x != y ? x < y : a.name.localizedStandardCompare(b.name) == .orderedAscending
        }
    }

    private static func withAudioFile(_ url: URL, _ read: (AudioFileID) -> Void) {
        var audio: AudioFileID?
        guard AudioFileOpenURL(url as CFURL, .readPermission, 0, &audio) == noErr, let audio else { return }
        read(audio)
        AudioFileClose(audio)
    }

    /// One of the properties that hand over an object to keep.
    private static func property(_ audio: AudioFileID, _ id: AudioFilePropertyID) -> AnyObject? {
        var size = UInt32(MemoryLayout<CFTypeRef?>.size), value: Unmanaged<AnyObject>?
        guard AudioFileGetProperty(audio, id, &size, &value) == noErr else { return nil }
        return value?.takeRetainedValue()
    }

    // MARK: Covers

    /// Covers given with Change Cover, kept with the app: the album's hash and when it was given, so
    /// nothing goes on showing the one before.
    private static var chosenDirectory: URL { URL.applicationSupportDirectory.appendingPathComponent("ps2-cd-covers", isDirectory: true) }

    static func hash(_ text: String) -> String {
        SHA256.hash(data: Data(text.utf8)).prefix(12).map { String(format: "%02x", $0) }.joined()
    }

    private static func chosenCovers(_ album: String) -> [URL] {
        let hash = hash(album), all = (try? FileManager.default.contentsOfDirectory(at: chosenDirectory, includingPropertiesForKeys: nil)) ?? []
        return all.filter { $0.lastPathComponent.hasPrefix("\(hash)-") }.sorted { $0.lastPathComponent < $1.lastPathComponent }
    }

    /// The cover given with Change Cover; else the folder's own picture, by its usual names, else the
    /// biggest (of a cover, a booklet page and a disc scan the likeliest front); else the first song's.
    /// Pictures loose in the music folder itself are no album's.
    private static func cover(of folder: URL, _ files: [File]) -> Cover? {
        if let chosen = chosenCovers(key(folder)).last { return .chosen(chosen) }
        if key(folder) != key(Self.music.directory) {
            let all = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.fileSizeKey], options: .skipsHiddenFiles)) ?? []
            func size(_ url: URL) -> Int { (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0 }
            let pictures = all.filter { coverTypes.contains($0.pathExtension.lowercased()) && size($0) > 0 }.sorted { size($0) > size($1) }
            func name(_ url: URL) -> String { url.deletingPathExtension().lastPathComponent.lowercased() }
            let named = ["cover", "folder", "front", "album", "albumart", "albumartsmall"].lazy.compactMap { usual in pictures.first { name($0) == usual } }.first
            if let found = named ?? pictures.first(where: { name($0).hasPrefix("albumart") }) ?? pictures.first { return .file(found) }
        }
        return files.first.flatMap { artwork($0.url) == nil ? nil : .song($0.url) }
    }

    private static func artwork(_ song: URL) -> Data? {
        var data: Data?
        withAudioFile(song) { data = property($0, kAudioFilePropertyAlbumArtwork) as? Data }
        return data
    }

    /// A cover's picture, no more than `size` across.
    static func picture(_ cover: Cover, size: Int) -> CGImage? {
        if case .song(let url) = cover { return artwork(url).flatMap { thumbnail(CGImageSourceCreateWithData($0 as CFData, nil), size) } }
        return thumbnail(CGImageSourceCreateWithURL(cover.url as CFURL, nil), size)
    }

    private static func thumbnail(_ source: CGImageSource?, _ size: Int) -> CGImage? {
        let options = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: size,
                       kCGImageSourceCreateThumbnailWithTransform: true] as CFDictionary
        return source.flatMap { CGImageSourceCreateThumbnailAtIndex($0, 0, options) }
    }

    /// The middle square of a cover, for a face of a cube.
    static func square(_ cover: Cover, size: Int) -> CGImage? {
        guard let picture = picture(cover, size: size) else { return nil }
        let side = min(picture.width, picture.height)
        return picture.cropping(to: CGRect(x: (picture.width - side) / 2, y: (picture.height - side) / 2, width: side, height: side))
    }

    /// Change Cover; false when `file` is no picture.
    static func setCover(_ album: String, from file: URL) -> Bool {
        let old = chosenCovers(album)
        guard let picture = thumbnail(CGImageSourceCreateWithURL(file as CFURL, nil), 1024),
              let jpeg = UIImage(cgImage: picture).jpegData(compressionQuality: 0.9) else { return false }
        do {
            try FileManager.default.createDirectory(at: chosenDirectory, withIntermediateDirectories: true)
            try jpeg.write(to: chosenDirectory.appendingPathComponent("\(hash(album))-\(Int(Date.now.timeIntervalSince1970 * 1000)).jpg"), options: .atomic)
        } catch {
            return false
        }
        old.forEach { try? FileManager.default.removeItem(at: $0) }
        return true
    }

    /// Original Cover: back to the one the album comes with.
    static func clearCover(_ album: String) {
        chosenCovers(album).forEach { try? FileManager.default.removeItem(at: $0) }
    }

    // MARK: Import and Delete

    /// Puts `file` into its folder, beside what is there; false when it is nothing it plays. The app's own
    /// copy from a picker is moved, so a film doesn't take its space twice.
    func add(_ file: URL) -> Bool {
        guard plays(file) else { return false }
        let name = file.deletingPathExtension().lastPathComponent, type = file.pathExtension
        var to = directory.appendingPathComponent(file.lastPathComponent), number = 2
        while FileManager.default.fileExists(atPath: to.path) {
            to = directory.appendingPathComponent("\(name) \(number).\(type)")
            number += 1
        }
        let isOurs = Self.isInside(file, FileManager.default.temporaryDirectory)
        return (try? isOurs ? FileManager.default.moveItem(at: file, to: to) : FileManager.default.copyItem(at: file, to: to)) != nil
    }

    private static func isInside(_ file: URL, _ folder: URL) -> Bool {
        file.resolvingSymlinksInPath().path.hasPrefix(folder.resolvingSymlinksInPath().path + "/")
    }

    /// Removes Import's copies, and the folder they leave empty, or with nothing but an album's covers. Files
    /// outside ARMSX2's own folder are left alone. False when one would not go.
    func delete(_ files: [File]) -> Bool {
        let manager = FileManager.default, root = directory.resolvingSymlinksInPath().path + "/"
        var all = true
        for file in files {
            let url = file.url.resolvingSymlinksInPath()
            guard url.path.hasPrefix(root), (try? manager.removeItem(at: url)) != nil || !manager.fileExists(atPath: url.path) else {
                all = false
                continue
            }
            var folder = url.deletingLastPathComponent()
            while folder.path.hasPrefix(root), let left = try? manager.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil),
                  left.allSatisfy({ $0.lastPathComponent == ".DS_Store" || self == .music && Self.coverTypes.contains($0.pathExtension.lowercased()) }),
                  (try? manager.removeItem(at: folder)) != nil {
                folder.deleteLastPathComponent()
            }
        }
        return all
    }
}
#endif
