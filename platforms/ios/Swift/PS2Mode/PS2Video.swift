// PS2Video.swift — a video's pictures and sound for the DVD player, by the system's own player
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation
import Metal
import QuartzCore
import UIKit

enum PS2VideoState { case opening, ready, ended, failed }

/// A video open in the DVD player: it keeps its own time and hands over the picture to show.
@MainActor
protocol PS2VideoPlayer: AnyObject {
    var state: PS2VideoState { get }
    /// Why it failed, for the log.
    var failure: String? { get }
    /// In pixels as shown, upright and at the video's own shape; zero until it is known.
    var size: SIMD2<Float> { get }
    var turns: Int { get }
    var duration: Double { get }
    var position: Double { get }
    var isPlaying: Bool { get set }
    var volume: Float { get set }
    /// Something outside stopped it: a call, or the headphones pulled out.
    var isHeld: Bool { get }
    func seek(to seconds: Double)
    /// Plays the sound in `language` (nil: the video's own choice) where it has it.
    func setLanguage(_ language: String?)
    /// The picture for now, when it is another than the last, as it is stored: `turns` quarter turns
    /// clockwise bring it upright.
    func nextPicture() -> MTLTexture?
    func close()
}

/// What iOS decodes itself: MP4, MOV and their kin.
@MainActor
final class PS2SystemVideo: PS2VideoPlayer {
    private let player: AVPlayer
    private let item: AVPlayerItem
    private let output: AVPlayerItemVideoOutput
    private var textures: CVMetalTextureCache?
    /// The last pictures, kept until the GPU has surely drawn them.
    private var kept: [CVMetalTexture] = []
    private var opening: Task<Void, Never>?
    private var ending: (any NSObjectProtocol)?
    /// Where it is on its way to: the item goes on telling the old time until it is there.
    private var target: Double?
    private var isReady = false, hasEnded = false, hasFailed = false
    /// How often it was asked for a picture while it played and had none yet.
    private var waits = 0
    private let start: Double
    private(set) var duration = 0.0
    private(set) var turns = 0

    init(_ url: URL, from start: Double, language: String?, device: MTLDevice) {
        self.start = start
        let asset = AVURLAsset(url: url, options: [AVURLAssetPreferPreciseDurationAndTimingKey: true])
        item = AVPlayerItem(asset: asset)
        // In the menu's own colours: HDR is brought down to them.
        output = AVPlayerItemVideoOutput(outputSettings: [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA, kCVPixelBufferMetalCompatibilityKey as String: true,
            AVVideoColorPropertiesKey: [
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2, AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2,
            ],
        ])
        item.add(output)
        player = AVPlayer()
        player.actionAtItemEnd = .pause
        CVMetalTextureCacheCreate(nil, nil, device, nil, &textures)
        ending = NotificationCenter.default.addObserver(forName: AVPlayerItem.didPlayToEndTimeNotification, object: item, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.hasEnded = true }
        }
        opening = Task { [weak self] in
            guard let track = try? await asset.loadTracks(withMediaType: .video).first,
                  let (length, turn, isDecodable) = try? await (asset.load(.duration), track.load(.preferredTransform), track.load(.isDecodable)) else {
                self?.hasFailed = true
                return
            }
            guard let self, !Task.isCancelled else { return }
            // Pictures or sound iOS can't decode (a film's DTS) it leaves out without a word: FFmpeg has a decoder.
            if ARMSX2Media.isAvailable {
                let hears = await Self.hears(asset)
                guard isDecodable, hears else {
                    hasFailed = true
                    return
                }
            }
            turns = (Int((atan2(turn.b, turn.a) / (.pi / 2)).rounded()) + 4) % 4
            duration = length.isNumeric ? length.seconds : 0
            player.replaceCurrentItem(with: item)
            await choose(language)
            if start > 0 { seek(to: start) }
            guard !Task.isCancelled else { return }
            isReady = true
            if isPlaying { player.play() }
        }
    }

    private static func hears(_ asset: AVURLAsset) async -> Bool {
        for sound in (try? await asset.loadTracks(withMediaType: .audio)) ?? [] where (try? await sound.load(.isDecodable)) == true { return true }
        let path = asset.url.path
        return await Task.detached { ARMSX2Media.sounds(in: path) == 0 }.value
    }

    var state: PS2VideoState {
        hasFailed || item.status == .failed ? .failed : hasEnded ? .ended : isReady && item.status == .readyToPlay ? .ready : .opening
    }

    var failure: String? { item.error.map { "\($0)" } }

    var size: SIMD2<Float> { [Float(item.presentationSize.width), Float(item.presentationSize.height)] }

    var position: Double {
        // Given up on, it was never seen: the next player starts where this one did.
        if hasFailed { return start }
        if let target { return target }
        let now = item.currentTime()
        return now.isNumeric ? max(now.seconds, 0) : 0
    }

    var isPlaying = false {
        didSet {
            guard isReady, isPlaying != oldValue else { return }
            isPlaying ? player.play() : player.pause()
        }
    }

    var volume: Float {
        get { player.volume }
        set { player.volume = newValue }
    }

    var isHeld: Bool { isReady && isPlaying && player.timeControlStatus == .paused && !hasEnded }

    func seek(to seconds: Double) {
        (hasEnded, target) = (false, seconds)
        item.seek(to: CMTime(seconds: seconds, preferredTimescale: 600), toleranceBefore: .zero, toleranceAfter: .zero) { [weak self] isDone in
            guard isDone else { return }
            Task { @MainActor in if self?.target == seconds { self?.target = nil } }
        }
    }

    func setLanguage(_ language: String?) { Task { await choose(language) } }

    private func choose(_ language: String?) async {
        guard let group = try? await item.asset.loadMediaSelectionGroup(for: .audible) else { return }
        let wanted = language.flatMap { language in group.options.first { $0.locale?.language.languageCode == Locale.LanguageCode(language) } }
        if let option = wanted ?? group.defaultOption { item.select(option, in: group) }
    }

    func nextPicture() -> MTLTexture? {
        let now = isPlaying ? output.itemTime(forHostTime: CACurrentMediaTime()) : item.currentTime()
        guard let textures, output.hasNewPixelBuffer(forItemTime: now),
              let buffer = output.copyPixelBuffer(forItemTime: now, itemTimeForDisplay: nil) else {
            // Some it says it decodes and never shows; two seconds on, that is one of them.
            if kept.isEmpty, isReady, player.timeControlStatus == .playing { waits += 1 }
            if waits > 120, ARMSX2Media.isAvailable { hasFailed = true }
            return nil
        }
        var made: CVMetalTexture?
        CVMetalTextureCacheCreateTextureFromImage(nil, textures, buffer, nil, PS2Renderer.pixelFormat,
                                                  CVPixelBufferGetWidth(buffer), CVPixelBufferGetHeight(buffer), 0, &made)
        guard let made else { return nil }
        kept = kept.suffix(4) + [made]
        return CVMetalTextureGetTexture(made)
    }

    func close() {
        opening?.cancel()
        ending.map(NotificationCenter.default.removeObserver)
        player.pause()
        player.replaceCurrentItem(with: nil)
    }

    /// A picture from a video for the list: a frame a tenth of the way in.
    nonisolated static func thumbnail(_ url: URL) async -> UIImage? {
        if PS2Media.videos.systemPlays(url), let picture = await systemThumbnail(url) { return UIImage(cgImage: picture) }
        return ARMSX2Media.picture(from: url.path, width: 384)
    }

    nonisolated private static func systemThumbnail(_ url: URL) async -> CGImage? {
        let asset = AVURLAsset(url: url), maker = AVAssetImageGenerator(asset: asset)
        maker.appliesPreferredTrackTransform = true
        maker.maximumSize = CGSize(width: 384, height: 384)
        let length = (try? await asset.load(.duration))?.seconds ?? 0
        return try? await maker.image(at: CMTime(seconds: min(max(length.isFinite ? length / 10 : 0, 0), 60), preferredTimescale: 600)).image
    }
}
#endif
