// PS2Cd.swift — the CD Player: music as audio CDs, one for each folder of songs
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation
import simd
import UIKit

/// Plays a CD a track at a time as the console's player plays a disc: on through its tracks, in order or
/// shuffled, once or over again.
@MainActor
final class PS2CdPlayer {
    enum State { case stopped, playing, paused }
    enum Repeat: Int, CaseIterable { case off, one, all }

    /// The screen stays on while it plays: a locked phone would stop it.
    private(set) var state = State.stopped { didSet { if state != oldValue { UIApplication.shared.isIdleTimerDisabled = state == .playing } } }
    private(set) var tracks: [PS2Media.File] = []
    var track = 0
    var repeats = Repeat.off
    var shuffles = false { didSet { order = makeOrder(from: track) } }
    /// Repeat A-B: where A and B are in the track, in seconds.
    private(set) var a: Double?, b: Double?
    private var player: AVAudioPlayer?
    private var decoding: Task<Void, Never>?
    private lazy var ending = Ending { [weak self] in self?.finished($0) }
    private var order: [Int] = []
    private var isHeld = false
    private var taken: PS2SoundTaken?

    init() { taken = PS2SoundTaken { [weak self] in self?.pause() } }

    var position: Double { player?.currentTime ?? 0 }

    /// Puts a CD's tracks in, stopped at `index`.
    func load(_ tracks: [PS2Media.File], at index: Int) {
        stop()
        (self.tracks, track) = (tracks, index)
        order = makeOrder(from: index)
    }

    private func makeOrder(from first: Int) -> [Int] {
        shuffles ? [first] + tracks.indices.filter { $0 != first }.shuffled() : Array(tracks.indices)
    }

    func play() {
        guard state != .playing else { return }
        if let player, state == .paused {
            if player.play() { state = .playing }
        } else {
            start(track)
        }
    }

    private func start(_ index: Int, skipping: Int = 0) {
        stop()
        guard tracks.indices.contains(index) else { return }
        track = index
        let song = tracks[index].url
        if PS2Media.music.systemPlays(song), sound(song) { return }
        guard ARMSX2Media.isAvailable || PS2Midi.plays(song) else { return pass(skipping) }
        // The disc turns while the song is read.
        state = .playing
        decoding = Task { [weak self] in
            let wav = await PS2DecodedSongs.shared.wav(of: song)
            guard let self, !Task.isCancelled else { return }
            if wav.map(sound) != true { pass(skipping) }
        }
    }

    private func sound(_ song: URL) -> Bool {
        player = try? AVAudioPlayer(contentsOf: song)
        player?.delegate = ending
        guard player?.play() == true else {
            player = nil
            return false
        }
        state = .playing
        // The next one ready in time, when it needs decoding.
        if let next = next(wraps: repeats == .all).map({ tracks[$0].url }), !PS2Media.music.systemPlays(next) {
            Task { await PS2DecodedSongs.shared.wav(of: next) }
        }
        return true
    }

    /// A song it can't read is passed over, as a disc's data track is; none of them, and it stops.
    private func pass(_ skipped: Int) {
        ps2ModeLog("cd: could not play \(tracks[track].url.lastPathComponent)")
        stop()
        if skipped < tracks.count, let next = next(wraps: repeats == .all) { start(next, skipping: skipped + 1) }
    }

    private func next(wraps: Bool) -> Int? {
        guard let at = order.firstIndex(of: track) else { return order.first }
        return at + 1 < order.count ? order[at + 1] : wraps ? order.first : nil
    }

    private func go(to index: Int) {
        if state == .stopped { track = index } else { start(index) }
    }

    func next() { next(wraps: true).map(go) }

    /// Back to the start of the track; in its first two seconds, to the one before it.
    func previous() {
        if let player, player.currentTime > 2 { return player.currentTime = 0 }
        guard let at = order.firstIndex(of: track) else { return }
        go(to: at > 0 ? order[at - 1] : order[order.count - 1])
    }

    func seek(by seconds: Double) {
        guard let player else { return }
        player.currentTime = min(max(player.currentTime + seconds, 0), max(player.duration - 0.5, 0))
    }

    func pause() {
        guard state == .playing else { return }
        // Still decoding, it doesn't start; Play starts it again.
        decoding?.cancel()
        player?.pause()
        state = .paused
    }

    func stop() {
        decoding?.cancel()
        player?.stop()
        (player, state, a, b) = (nil, .stopped, nil, nil)
    }

    /// A where the track is, then B, then off again.
    func markAB() {
        guard let from = a else { return a = position }
        if b == nil, position > from + 0.5 { b = position } else { (a, b) = (nil, nil) }
    }

    /// Past B, back to A; asked every frame.
    func turnBack() {
        if state == .playing, let a, let b, position >= b { player?.currentTime = a }
    }

    /// A track of the CD was deleted: the others keep their places in the order.
    func drop(_ index: Int) {
        guard tracks.indices.contains(index) else { return }
        if index == track { stop() }
        tracks.remove(at: index)
        if track > index { track -= 1 }
        track = min(track, max(tracks.count - 1, 0))
        order = order.filter { $0 != index }.map { $0 > index ? $0 - 1 : $0 }
    }

    /// The app goes to the background, where a CD playing waits, or comes back, and it goes on.
    func setRunning(_ running: Bool) {
        if !running, state == .playing {
            pause()
            isHeld = true
        } else if running, isHeld {
            isHeld = false
            if state == .paused { play() }
        }
    }

    private func finished(_ song: ObjectIdentifier) {
        guard let player, ObjectIdentifier(player) == song else { return }
        if repeats == .one { return start(track) }
        if let next = next(wraps: repeats == .all) { start(next) } else { stop() }
    }

    private final class Ending: NSObject, AVAudioPlayerDelegate {
        private let done: @MainActor (ObjectIdentifier) -> Void

        init(_ done: @escaping @MainActor (ObjectIdentifier) -> Void) { self.done = done }

        nonisolated func audioPlayerDidFinishPlaying(_ player: AVAudioPlayer, successfully flag: Bool) {
            let song = ObjectIdentifier(player)
            Task { @MainActor in done(song) }
        }
    }
}

/// The Audio CD beside the memory cards in the Browser: its CDs, a CD's tracks as the BIOS lists them (a
/// cube for each), and the player, whose cube turns while it plays.
@MainActor
final class PS2Cd {
    /// The player's buttons, left to right.
    enum Button: Int, CaseIterable { case previous, back, forward, next, play, pause, stop }

    /// Frames from the press to the track playing: the disc coming up to speed.
    private static let spinUp: Float = 70

    private let controller: PS2Controller
    private let askForFile: (PS2FileRequest) -> Void
    let player = PS2CdPlayer()
    private var albums: [PS2Media.Album]?
    private var reading: Task<Void, Never>?
    /// The CD that is open, and its picture for the cubes.
    private(set) var album: PS2Media.Album?
    private(set) var picture: CGImage?
    private(set) var isInPlayer = false
    private var switchedAt = -Float.infinity
    /// The frame the disc is up to speed and its track starts, unless a button decides first.
    private var startsAt: Float?
    /// How many frames the player's cube has turned.
    private(set) var turned: Float = 0
    /// The first row of cubes in sight, and the orb on its way between them.
    fileprivate(set) var top = 0
    fileprivate var orb: SIMD2<Float>?

    init(_ controller: PS2Controller, askForFile: @escaping (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    /// It is open: the menu's own music waits.
    var isOpen: Bool { album != nil }

    static var showsCovers: Bool {
        get { UserDefaults.standard.object(forKey: "ps2.cd.covers") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "ps2.cd.covers") }
    }

    // MARK: The CDs

    func node() -> PS2Node {
        let folder = PS2Folder(.grid) { [weak self] in
            guard let self else { return [] }
            guard let albums else { return [.line("cd.loading", ps2Text("Loading…"))] }
            guard !albums.isEmpty else {
                return [.line("cd.none", ps2Text("No music yet. Press Triangle to add a folder of songs or import songs. Each folder plays as a CD."))]
            }
            return albums.map(item)
        }
        let types = PS2Media.music.types.map { $0.uppercased() }.joined(separator: ", ")
        folder.footnote = ps2Text("Supported files: %@", types)
        folder.tools = { [weak self] in self?.tools() ?? [] }
        // Read again each time it is opened, so songs copied in meanwhile are there.
        folder.onOpen = { [weak self] in self?.read() }
        return PS2Node(key: "disc.cd", title: ps2Text("Audio CD"), kind: .folder(folder), art: .disc(.audio))
    }

    private func read() {
        let added = PS2Media.music.reachable()
        reading?.cancel()
        reading = Task {
            let found = await Task.detached(priority: .userInitiated) { PS2Media.albums(added) }.value
            guard !Task.isCancelled else { return }
            albums = found
            if !controller.isBusy { controller.reload() }
        }
    }

    private func item(_ album: PS2Media.Album) -> PS2Node {
        var options = [PS2Option(title: ps2Text("Change Cover")) { [weak self] in self?.changeCover(album) }]
        if case .chosen? = album.cover {
            options.append(PS2Option(title: ps2Text("Original Cover")) { [weak self] in
                PS2Media.clearCover(album.key)
                self?.read()
            })
        }
        if album.isOwn { options.append(PS2Option(title: ps2Text("Delete")) { [weak self] in self?.delete(album) }) }
        var art = PS2Art.disc(.audio)
        if Self.showsCovers, let cover = album.cover {
            art = .picture(key: "cd:\(cover.url.path)") { PS2Media.picture(cover, size: 512).map { UIImage(cgImage: $0) } }
        }
        return PS2Node(key: "album:\(album.key)", title: album.title, kind: .action { [weak self] in self?.open(album) },
                       value: { ps2Text("%d tracks", album.files.count) }, options: options, art: art)
    }

    private func tools() -> [PS2Option] {
        var list = [
            PS2Option(title: "\(ps2Text("Album Covers")): \(ps2Text(Self.showsCovers ? "On" : "Off"))") { Self.showsCovers.toggle() },
            PS2Option(title: ps2Text("Add Folder")) { [weak self] in
                self?.askForFile(.open([.folder]) { url in
                    guard let self else { return }
                    PS2Media.music.addFolder(url) ? self.read() : self.controller.tell(ps2Text("That file could not be added."))
                })
            },
            PS2Option(title: ps2Text("Import Songs")) { [weak self] in
                self?.askForFile(.open(PS2Media.music.pickerTypes) { url in self?.add(url) })
            },
        ]
        let added = PS2Media.music.folders
        if !added.isEmpty {
            list.append(PS2Option(title: ps2Text("Remove Folder")) { [weak self] in
                self?.controller.show(ps2Text("Remove Folder"), added.map { folder in
                    PS2Option(title: folder.name) {
                        PS2Media.music.removeFolder(folder.bookmark)
                        self?.read()
                    }
                })
            })
        }
        return list
    }

    private func add(_ url: URL) {
        Task {
            let isAdded = await controller.work(ps2Text("Importing…")) { PS2Media.music.add(url) }
            if !isAdded { controller.tell(ps2Text("That file could not be added.")) }
            read()
        }
    }

    private func changeCover(_ album: PS2Media.Album) {
        askForFile(.open([.image]) { [weak self] url in
            Task {
                let isSet = await Task.detached(priority: .userInitiated) { PS2Media.setCover(album.key, from: url) }.value
                if isSet { Self.showsCovers = true } else { self?.controller.tell(ps2Text("That file could not be added.")) }
                self?.read()
            }
        })
    }

    private func delete(_ album: PS2Media.Album) {
        controller.ask("\(ps2Text("Delete"))\n\(album.title)\n\(ps2Text("%d tracks", album.files.count))") { [weak self] in
            Task {
                let isGone = await Task.detached(priority: .userInitiated) { PS2Media.music.delete(album.files) }.value
                if isGone { PS2Media.clearCover(album.key) } else { self?.controller.tell(ps2Text("That could not be deleted.")) }
                self?.read()
            }
        }
    }

    // MARK: A CD's tracks

    private func open(_ album: PS2Media.Album) {
        let depth = controller.levels.count
        Task { [self] in
            let cover = Self.showsCovers ? album.cover : nil
            let (tracks, picture) = await Task.detached(priority: .userInitiated) {
                (PS2Media.tracks(album), cover.flatMap { PS2Media.square($0, size: 512) })
            }.value
            // Gone elsewhere while the tags were read.
            guard controller.levels.count == depth, controller.levels.last?.node.key == "disc.cd", !controller.isBusy else { return }
            player.load(tracks, at: 0)
            (self.album, self.picture, isInPlayer, switchedAt, startsAt, turned, top, orb) = (album, picture, false, -.infinity, nil, 0, 0, nil)
            let folder = PS2Folder(.cd) { [weak self] in
                guard let self else { return [] }
                return player.tracks.indices.map { index in
                    PS2Node(key: "track:\(index)", title: ps2Text("Track %d", index + 1), kind: .action { [weak self] in self?.enter(index) })
                }
            }
            folder.tools = { [weak self] in self?.playOptions() ?? [] }
            folder.toolsTitle = ps2Text("Play Options")
            folder.onClose = { [weak self] in
                guard let self else { return }
                player.load([], at: 0)
                (self.album, self.picture, startsAt) = (nil, nil, nil)
            }
            controller.push(PS2Node(key: "cd:\(album.key)", title: album.title, kind: .folder(folder)), sound: nil)
        }
    }

    /// Cross on a track: the player comes in, and the track plays once the disc is up to speed. The one
    /// playing already goes on.
    private func enter(_ index: Int) {
        if player.state == .stopped || player.track != index {
            player.load(player.tracks, at: index)
            startsAt = controller.frame + Self.spinUp
        }
        let folder = PS2Folder(.cdPlay) { [weak self] in
            Button.allCases.map { button in
                PS2Node(key: "cd.\(button)", title: "", kind: .action { [weak self] in self?.press(button) })
            }
        }
        folder.tools = { [weak self] in self?.playOptions() ?? [] }
        folder.toolsTitle = ps2Text("Play Options")
        folder.onClose = { [weak self] in
            guard let self else { return }
            (isInPlayer, switchedAt) = (false, controller.frame)
            // Back on the list the track in the player is the chosen one.
            if let level = controller.levels.last, level.folder.layout == .cd { level.focus = player.track }
        }
        controller.push(PS2Node(key: "cd.player", title: album?.title ?? "", kind: .folder(folder)), sound: nil)
        controller.levels.last?.focus = Button.play.rawValue
        (isInPlayer, switchedAt) = (true, controller.frame)
    }

    private func press(_ button: Button) {
        // While the disc comes up to speed Play, Pause and Stop decide, not the wait; the others pick
        // the track it starts.
        if [.play, .pause, .stop].contains(button) { startsAt = nil }
        switch button {
        case .previous: player.previous()
        case .next: player.next()
        case .back: player.seek(by: -10)
        case .forward: player.seek(by: 10)
        case .play: player.play()
        case .pause: player.state == .paused ? player.play() : player.pause()
        case .stop: player.stop()
        }
    }

    /// Start: Play and Pause in one.
    func start() { press(player.state == .playing ? .pause : .play) }

    /// L1 and R1.
    func step(_ by: Int) { by < 0 ? player.previous() : player.next() }

    private func playOptions() -> [PS2Option] {
        let words = ["Off", "One Track", "All Tracks"]
        var list = [
            PS2Option(title: "\(ps2Text("Shuffle")): \(ps2Text(player.shuffles ? "On" : "Off"))") { [player] in player.shuffles.toggle() },
            PS2Option(title: "\(ps2Text("Repeat")): \(ps2Text(words[player.repeats.rawValue]))") { [player] in
                player.repeats = .init(rawValue: (player.repeats.rawValue + 1) % 3) ?? .off
            },
        ]
        if isInPlayer {
            let word = player.a == nil ? "Repeat A-B: Set A" : player.b == nil ? "Repeat A-B: Set B" : "Repeat A-B: Off"
            list.append(PS2Option(title: ps2Text(word)) { [player] in player.markAB() })
        } else if let index = controller.levels.last?.focus, player.tracks.indices.contains(index), player.tracks[index].isOwn {
            let file = player.tracks[index]
            list.append(PS2Option(title: ps2Text("Delete")) { [weak self] in self?.delete(file) })
        }
        return list
    }

    /// A song leaves the CD, which closes once it has none.
    private func delete(_ file: PS2Media.File) {
        controller.ask("\(ps2Text("Delete"))\n\(file.songTitle)") { [weak self] in
            guard let self, let album else { return }
            if player.tracks.indices.contains(player.track), player.tracks[player.track] == file { player.stop() }
            Task {
                guard await Task.detached(priority: .userInitiated, operation: { PS2Media.music.delete([file]) }).value else {
                    return self.controller.tell(ps2Text("That could not be deleted."))
                }
                self.read()
                guard self.album == album, let index = self.player.tracks.firstIndex(of: file) else { return }
                self.player.drop(index)
                self.controller.reload()
                if self.player.tracks.isEmpty {
                    PS2Media.clearCover(album.key)
                    if self.controller.levels.last?.folder.layout == .cd { _ = self.controller.back() }
                }
            }
        }
    }

    // MARK: Every frame

    /// Frames since the list and the player last changed over.
    var switching: Float { controller.frame - switchedAt }
    /// How far the player has come in, 0...1.
    var playerShown: Float {
        let part = min(max(switching / PS2CdStage.switchFrames, 0), 1)
        return isInPlayer ? part : 1 - part
    }

    func advance(_ step: Float) {
        if let startsAt, controller.frame >= startsAt {
            self.startsAt = nil
            if player.state == .stopped { player.play() }
        }
        player.turnBack()
        // Its cube turns while a track plays, holds while it is paused, and stands square again stopped.
        switch player.state {
        case .playing: if switching >= PS2CdStage.switchFrames, !UIAccessibility.isReduceMotionEnabled { turned += step }
        case .paused: break
        case .stopped: turned = 0
        }
    }

    /// The modes that are on, as the player lists them.
    var modes: String {
        var list: [String] = player.shuffles ? [ps2Text("Shuffle")] : []
        if player.repeats != .off { list.append("\(ps2Text("Repeat")) \(ps2Text(player.repeats == .one ? "One Track" : "All Tracks"))") }
        if player.a != nil { list.append(player.b == nil ? "A-" : "A-B") }
        return list.joined(separator: "   ")
    }
}

extension PS2Ui {
    /// The player's buttons on the BIOS's sheet (TEXBCDPB) in pixels, and where each stands.
    nonisolated static let cdButtons: [(from: SIMD2<Float>, to: SIMD2<Float>, at: SIMD2<Float>)] = [
        ([0.5, 27.5], [41.5, 54.5], [290, 272]), ([0.5, 81.5], [37.5, 101], [336, 275.25]), ([0.5, 101.5], [37.5, 121], [385, 275.25]),
        ([0.5, 54.5], [41.5, 81.5], [425, 272]), ([0.5, 0.5], [38.5, 27.5], [480, 272]), ([41.5, 27.5], [64.5, 54.5], [528, 272]),
        ([38.5, 0.5], [62.5, 26.5], [565, 272]),
    ]
    private static let cdText = SIMD3<Float>(repeating: 0xBF), cdTitle = SIMD3<Float>(0xDB, 0xDB, 0), cdButton = SIMD3<Float>(repeating: 0x9F)

    func cdMark(_ index: Int, at: SIMD2<Float>, height: Float? = nil, _ ink: SIMD3<Float>, _ alpha: Float, _ blend: PS2Renderer.Blend = .alpha) {
        guard let buttons, index < Self.cdButtons.count else { return }
        let part = Self.cdButtons[index], size = part.to - part.from, scale = (height ?? size.y) / size.y
        gl.sprite(at, at + size * scale, uv: part.from / buttons.size, part.to / buttons.size, SIMD4(ink / 255 * 128, 128 * alpha))
        gl.flush(buttons.image, blend)
    }

    /// The CD Player over its scene: the list's names, numbers and orb, and the player's track, time and
    /// buttons, crossing over as the BIOS's do.
    func cd(_ cd: PS2Cd, _ stage: PS2CdStage, _ room: PS2CardStage) {
        guard let list = controller.levels.last(where: { $0.folder.layout == .cd }) else { return }
        cd.advance(step)
        let count = list.children.count, columns = PS2CdStage.columns(count), focus = min(max(list.focus, 0), max(count - 1, 0)), row = focus / columns
        cd.top = min(max(cd.top, row - PS2CdStage.rowsShown + 1), row)
        let shown = cd.playerShown, player = cd.player
        stage.draw(room, tracks: count, top: cd.top, playing: player.track, player: shown, isComing: cd.isInPlayer, turned: cd.turned, picture: cd.picture)
        gl.strips()
        if shown < 1, count > 0 { cdList(cd, room, list, focus, count, columns, (1 - shown) * pageAlpha) }
        if shown > 0 { cdPlayer(cd, shown * pageAlpha) }
        // The hints go as the screens change and come back after.
        let since = cd.switching, hintsShown = since < 9 ? 1 - since / 9 : since < 27 ? 0 : min((since - 27) / 9, 1)
        hints([(.cross, ps2Text("Enter")), (.circle, ps2Text("Back")), (.triangle, ps2Text("Play Options"))], alpha: hintsShown)
    }

    private func cdList(_ cd: PS2Cd, _ room: PS2CardStage, _ list: PS2Controller.Level, _ focus: Int, _ count: Int, _ columns: Int, _ alpha: Float) {
        let player = cd.player, beat = (107 + 96 * sin(controller.frame / 69 * 2 * .pi)) / 128
        func song(_ index: Int) -> String { player.tracks.indices.contains(index) ? player.tracks[index].songTitle : "" }
        art.disc(.audio, at: [49, 72], size: 58 / PS2IconRenderer.cellHeight, isChosen: false, alpha: alpha, ui: self)
        text(list.node.title, 76, 54.6, Self.cdText, 0.75, room: 360, alpha: alpha)
        text(ps2Text("Track %d", focus + 1), 618, 54.6, Self.cdTitle, 0.75, .right, alpha: alpha)
        // The song's own name, small under its number, which is all the BIOS gives.
        text(song(focus), 618, 76, Self.cdText, 0.45, .right, room: 260, alpha: alpha)
        let playing = player.state == .stopped ? nil : player.track
        if let playing {
            // In the band over the CD's name, which the BIOS leaves empty.
            let line = [ps2Text("Now Playing"), ps2Text("Track %d", playing + 1), song(playing), Self.clock(player.position)].joined(separator: "  ")
            let scale = fitted(line, 0.45, 520), height = 22 * scale
            cdMark(player.state == .paused ? PS2Cd.Button.pause.rawValue : PS2Cd.Button.play.rawValue, at: [84, 38 + 21 * scale - height / 2],
                   height: height, Ink.selected, alpha)
            text(line, 84 + 44 * scale, 38, Self.cdText, scale, alpha: alpha)
        }
        // The orb glides between the cubes.
        let to = PS2CdStage.project(PS2CdStage.face(focus, top: cd.top, of: count, isUpper: false) + [0, 0.6, 0])
        let at = UIAccessibility.isReduceMotionEnabled ? to : cd.orb.map { $0 + (to - $0) * (1 - exp(-step / 3)) } ?? to
        cd.orb = at
        room.glow(at: at, size: 122.9, [118, 118, 118, 128 * alpha])
        let first = cd.top * columns, last = min(count, first + columns * PS2CdStage.rowsShown)
        for index in first..<last {
            let face = PS2CdStage.face(index, top: cd.top, of: count, isUpper: true), p = PS2CdStage.project(face), scale = PS2CdStage.numberScale(face.z)
            // The playing track's number comes and goes in the cursor's colour.
            text("\(index + 1)", p.x, p.y - 20 * scale, index == playing ? Ink.selected : Self.cdText, scale, .centre,
                 alpha: alpha * (index == playing ? min(max(beat, 0.35), 1) : 100.0 / 128))
            guard !cd.isInPlayer else { continue }
            let middle = PS2CdStage.project(PS2CdStage.centre(index, top: cd.top, of: count)), reach = SIMD2<Float>(32, 30) * scale / 0.8
            spot(middle - reach, middle + reach, hold: { [controller] in
                controller.focus(index)
                controller.openOptions()
            }) { [controller] in list.focus == index ? controller.confirm() : controller.focus(index) }
        }
        // More rows below or above.
        func more(_ y: Float, _ way: Float) {
            for (p, ink) in [(SIMD2(308.4, y), SIMD3<Float>(40, 80, 180)), (SIMD2(331.6, y), [40, 80, 180]), (SIMD2(320, y + 15.5 * way), [0, 0, 160])] {
                gl.vertex(p, .zero, SIMD4(ink, 128 * alpha))
            }
            gl.flush(nil, .alpha)
        }
        if last < count { more(355.25, 1) }
        if first > 0 { more(104, -1) }
    }

    private func cdPlayer(_ cd: PS2Cd, _ alpha: Float) {
        let player = cd.player
        text(ps2Text("Track %d", player.track + 1), 433.5, 145, Self.cdTitle, 1, .centre, alpha: alpha)
        if player.tracks.indices.contains(player.track) {
            text(player.tracks[player.track].songTitle, 433.5, 180, Self.cdText, 0.5, .centre, room: 330, alpha: alpha)
        }
        let seconds = Int(player.position)
        text(ps2Text("%02d min. %02d sec.", seconds / 60, seconds % 60), 439, 217, Self.cdText, 1, .centre, room: 360, alpha: alpha)
        text(cd.modes, 618, 54.6, Self.cdText, 0.75, .right, room: 580, alpha: alpha)
        // The cursor's light swings past full, where the GS lays it on brighter; the playing button's
        // turns white with it.
        let swing = sin(controller.frame / 69 * 2 * .pi), cursor = cd.isInPlayer ? controller.levels.last?.focus : nil
        let playing: PS2Cd.Button = switch player.state { case .playing: .play; case .paused: .pause; case .stopped: .stop }
        for button in PS2Cd.Button.allCases {
            let index = button.rawValue, part = Self.cdButtons[index]
            if index == cursor {
                let light = (107 + 96 * swing) / 128
                cdMark(index, at: part.at, Ink.selected, alpha * min(max(light, 0), 1))
                if light > 1 { cdMark(index, at: part.at, Ink.selected, alpha * (light - 1), .add) }
            } else {
                let ink = button == playing ? simd_mix(Self.cdButton, SIMD3(repeating: 255), SIMD3(repeating: (swing + 1) / 2)) : Self.cdButton
                cdMark(index, at: part.at, ink, alpha)
            }
            guard cd.isInPlayer else { continue }
            spot(part.at - [4, 10], part.at + [part.to.x - part.from.x + 4, 40]) { [controller] in
                controller.levels.last?.focus == index ? controller.confirm() : controller.focus(index, sideways: true)
            }
        }
    }

    static func clock(_ seconds: Double) -> String { String(format: "%02d:%02d", Int(seconds) / 60, Int(seconds) % 60) }
}
#endif
