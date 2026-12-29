// PS2Film.swift — FFmpeg for what iOS itself doesn't play, in the DVD player and the CD Player
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation
import Metal

/// Tells when a call takes the sound or the headphones are pulled out, for the players the system doesn't
/// stop by itself.
@MainActor
final class PS2SoundTaken {
    private nonisolated(unsafe) var observers: [any NSObjectProtocol] = []

    init(_ then: @escaping @MainActor () -> Void) {
        for (name, key, value) in [
            (AVAudioSession.interruptionNotification, AVAudioSessionInterruptionTypeKey, AVAudioSession.InterruptionType.began.rawValue),
            (AVAudioSession.routeChangeNotification, AVAudioSessionRouteChangeReasonKey, AVAudioSession.RouteChangeReason.oldDeviceUnavailable.rawValue),
        ] {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { note in
                guard note.userInfo?[key] as? UInt == value else { return }
                MainActor.assumeIsolated { then() }
            })
        }
    }

    deinit { observers.forEach(NotificationCenter.default.removeObserver) }
}

/// A film FFmpeg plays: MKV, AVI, WMV, VOB and the like, or one with sound iOS has no decoder for.
@MainActor
final class PS2Film: PS2VideoPlayer {
    private var film: ARMSX2Film?
    private var opening: Task<Void, Never>?
    private var taken: PS2SoundTaken?
    private var hasFailed = false
    private var language: String?
    private let url: URL, device: MTLDevice
    private var isStopped = false
    var isHeld: Bool { isStopped || film?.isHeld == true }
    let turns = 0
    let failure: String? = nil

    init(_ url: URL, from start: Double, language: String?, device: MTLDevice) {
        (self.url, self.language, self.device) = (url, language, device)
        taken = PS2SoundTaken { [weak self] in self?.isStopped = self?.isPlaying == true }
        open(from: start)
    }

    private func open(from start: Double) {
        let (url, device) = (url, device)
        // Films name their languages in three letters, German and French in either of two ways.
        let languages = language.map { [$0, Locale.LanguageCode($0).identifier(.alpha3), ["de": "ger", "fr": "fre"][$0]].compactMap(\.self).joined(separator: ",") }
        opening = Task { [weak self] in
            // It reads the file's index.
            let film = await Task.detached(priority: .userInitiated) {
                ARMSX2Film(path: url.path, start: start, languages: languages ?? "", device: device)
            }.value
            guard let self, !Task.isCancelled else { return film?.close() ?? () }
            self.film = film
            hasFailed = film == nil
            film?.volume = volume
            if !isPlaying { film?.pause() }
        }
    }

    var state: PS2VideoState {
        guard let film else { return hasFailed ? .failed : .opening }
        return switch film.state {
        case .ended: .ended
        case .failed: .failed
        default: .ready
        }
    }

    var size: SIMD2<Float> { film.map { [Float($0.size.width), Float($0.size.height)] } ?? .zero }
    var duration: Double { film?.duration ?? 0 }
    var position: Double { film?.position ?? 0 }

    var isPlaying = false {
        didSet {
            isStopped = false
            isPlaying ? film?.play() : film?.pause()
        }
    }

    var volume: Float = 1 { didSet { film?.volume = volume } }

    func seek(to seconds: Double) { film?.seek(to: seconds) }

    /// The sound is picked as the film opens, so it opens again where it was.
    func setLanguage(_ language: String?) {
        guard language != self.language, let film else { return }
        self.language = language
        let place = film.position
        film.close()
        self.film = nil
        open(from: place)
    }

    func nextPicture() -> MTLTexture? { film?.nextPicture() }

    func close() {
        opening?.cancel()
        taken = nil
        film?.close()
        film = nil
    }
}

/// Songs iOS doesn't play (WMA, Matroska audio), decoded once to a WAV in the caches, which the CD Player
/// plays in their place. The last few are kept and the rest go: a WAV is ten megabytes a minute. The one playing and
/// the next always stay.
actor PS2DecodedSongs {
    static let shared = PS2DecodedSongs()
    private static let kept = 3, mostBytes = 1 << 30

    /// `song`'s WAV, decoded now if it has not been; nil when FFmpeg can't play it either.
    func wav(of song: URL) -> URL? {
        // Passed over while the ones before it were decoded.
        guard !Task.isCancelled else { return nil }
        let manager = FileManager.default
        let folder = URL.cachesDirectory.appendingPathComponent("ps2-cd", isDirectory: true)
        // A changed file is decoded again.
        let facts = try? song.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey])
        let stamp = "\(song.path)|\(facts?.fileSize ?? 0)|\(facts?.contentModificationDate?.timeIntervalSince1970 ?? 0)"
        let name = PS2Media.hash(stamp)
        let wav = folder.appendingPathComponent("\(name).wav"), part = folder.appendingPathComponent("\(name).part")
        if !manager.fileExists(atPath: wav.path) {
            try? manager.createDirectory(at: folder, withIntermediateDirectories: true)
            let isWritten = PS2Midi.plays(song) ? (try? Data(contentsOf: song)).flatMap { PS2Midi($0, type: song.pathExtension) }?.write(to: part) == true
                : ARMSX2Media.decodeSong(song.path, to: part.path)
            guard isWritten, (try? manager.moveItem(at: part, to: wav)) != nil else { return nil }
        }
        try? manager.setAttributes([.modificationDate: Date.now], ofItemAtPath: wav.path)
        let keys: Set<URLResourceKey> = [.contentModificationDateKey, .fileSizeKey]
        let all = ((try? manager.contentsOfDirectory(at: folder, includingPropertiesForKeys: Array(keys))) ?? []).map { url in
            let facts = try? url.resourceValues(forKeys: keys)
            return (url: url, used: facts?.contentModificationDate ?? .distantPast, size: facts?.fileSize ?? 0)
        }
        var bytes = 0
        for (i, file) in all.filter({ $0.url.pathExtension == "wav" }).sorted(by: { $0.used > $1.used }).enumerated() {
            bytes += file.size
            if i >= Self.kept || i >= 2 && bytes > Self.mostBytes { try? manager.removeItem(at: file.url) }
        }
        // Left by the app being closed while it decoded.
        for file in all where file.url.pathExtension == "part" { try? manager.removeItem(at: file.url) }
        return wav
    }
}
#endif
