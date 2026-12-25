// PS2Audio.swift — plays the PS2 menu's own sounds and music
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation

/// The BIOS's menu effects (SNDOSDD), its startup music (SNDBOOTS) and its themes, all from the BIOS
/// the user supplies. The app's UI audio volume applies to everything.
@MainActor
final class PS2Audio {
    /// The effects each sound is made of, as the OSD's code plays them.
    enum Effect: String, CaseIterable {
        case step, sideways, enter, back, error, open, close, card

        var numbers: [Int] {
            switch self {
            case .step: [5]
            case .sideways: [6]
            case .enter: [4]
            case .back: [10]
            case .error: [11]
            case .open: [2, 3]
            case .close: [0, 1]
            case .card: [7, 8]
            }
        }
    }

    private struct Rendered: Sendable {
        var boot: [Int16]?
        var effects: [Effect: [Int16]] = [:]
    }

    private static let format = AVAudioFormat(standardFormatWithSampleRate: Double(PS2Sound.rate), channels: 2)!

    private let engine = AVAudioEngine()
    private let bootNode = AVAudioPlayerNode()
    private let effectNodes = (0..<4).map { _ in AVAudioPlayerNode() }
    private var nextEffectNode = 0
    private var effects: [Effect: AVAudioPCMBuffer] = [:]
    private var boot: AVAudioPCMBuffer?
    private var music: PS2MusicPlayer?
    private var observer: (any NSObjectProtocol)?
    private var isHeld = true

    /// Renders the sounds in the background; until they are ready nothing plays.
    init(bios: PS2Bios) {
        for node in [bootNode] + effectNodes {
            engine.attach(node)
            engine.connect(node, to: engine.mainMixerNode, format: Self.format)
        }
        music = PS2MusicPlayer(bios: bios, theme: "SNDWARNS", format: Self.format)
        if let node = music?.node {
            engine.attach(node)
            engine.connect(node, to: engine.mainMixerNode, format: Self.format)
        }
        // Another output (headphones, a speaker) stops the engine.
        observer = NotificationCenter.default.addObserver(
            forName: .AVAudioEngineConfigurationChange, object: engine, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { if let self, !self.isHeld { self.resume() } } }
        Task { [weak self] in
            let boot = await Task.detached(priority: .userInitiated) { PS2Synth.bootMusic(bios) }.value
            self?.boot = boot.flatMap(Self.buffer)
            let effects = await Task.detached(priority: .userInitiated) { Self.render(bios) }.value
            self?.effects = effects.compactMapValues(Self.buffer)
        }
    }

    isolated deinit {
        observer.map(NotificationCenter.default.removeObserver)
        engine.stop()
    }

    var volume: Double = 1 {
        didSet { engine.mainMixerNode.outputVolume = Float(volume) }
    }

    /// Starts the engine, or starts it again after the background or another output stopped it.
    func resume() {
        isHeld = false
        guard !engine.isRunning else { return }
        do {
            try engine.start()
            ([bootNode] + effectNodes + [music?.node].compactMap { $0 }).forEach { $0.play() }
        } catch {
            NSLog("[PS2Mode] audio: %@", error.localizedDescription)
        }
    }

    /// Holds the sounds, whatever the output does meanwhile: a game may be using it.
    func pause() {
        isHeld = true
        engine.pause()
    }

    func play(_ effect: Effect, for event: String) {
        guard engine.isRunning, let buffer = effects[effect] else { return }
        ps2ModeLog("sound: \(event) plays SNDOSDD \(effect.numbers) (\(effect.rawValue))")
        let node = effectNodes[nextEffectNode]
        nextEffectNode = (nextEffectNode + 1) % effectNodes.count
        node.scheduleBuffer(buffer, at: nil, options: .interrupts)
    }

    /// Starts the startup's music; false while it is still being made.
    func playBoot() -> Bool {
        guard let boot else { return false }
        ps2ModeLog("sound: startup plays SNDBOOTS")
        bootNode.scheduleBuffer(boot)
        return true
    }

    /// The main theme, fading in; it goes on from where it is if it already plays.
    func playTheme() {
        music?.play()
    }

    /// Fades the theme out; `playTheme` goes on with it.
    func hushTheme() {
        music?.hush()
    }

    /// How loud the theme is against the effects, 0...1.
    var musicVolume: Double = 0.5 {
        didSet { music?.node.volume = Float(musicVolume) }
    }

    /// Fades all the music out for good, as PS2 Mode is left.
    func stopMusic() {
        music?.stop()
        Task {
            for step in (0..<26).reversed() {
                bootNode.volume = Float(step) / 26
                try? await Task.sleep(for: .milliseconds(50))
            }
        }
    }

    /// One gain for all the effects, so each keeps its loudness against the others as on the console.
    private nonisolated static func render(_ bios: PS2Bios) -> [Effect: [Int16]] {
        guard let hd = bios.resource("SNDIMAGE", "SNDOSDDH"), let bd = bios.resource("SNDIMAGE", "SNDOSDDB") else { return [:] }
        var mixes: [Effect: PS2Mix] = [:]
        for effect in Effect.allCases { mixes[effect] = PS2Sound.mixEffects(hd, bd, effect.numbers) }
        let gain = 0.9 / max(mixes.values.map(\.peak).max() ?? 1, 1e-6)
        var pcm = mixes.mapValues { $0.pcm(gain: gain) }
        // But a card's sweep is lifted up to twice: small speakers give little of its low notes.
        if let card = mixes[.card] { pcm[.card] = card.pcm(gain: gain * min(max(0.95 / max(card.peak * gain, 1e-6), 1), 2)) }
        return pcm
    }

    private static func buffer(_ pcm: [Int16]) -> AVAudioPCMBuffer? {
        let frames = pcm.count / 2
        guard frames > 0, let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(frames)),
              let channels = buffer.floatChannelData else { return nil }
        buffer.frameLength = AVAudioFrameCount(frames)
        for i in 0..<frames {
            channels[0][i] = Float(pcm[i * 2]) / 32_768
            channels[1][i] = Float(pcm[i * 2 + 1]) / 32_768
        }
        return buffer
    }
}

/// One of the menu's themes, an intro and then a loop back to its loop mark for ever. A five-minute loop
/// is too long to render up front, so it is synthesised a block at a time on its own queue, which owns
/// everything here but `node`.
final class PS2MusicPlayer: @unchecked Sendable {
    let node = AVAudioPlayerNode()
    private let queue = DispatchQueue(label: "ps2-music", qos: .userInitiated)
    private let bios: PS2Bios
    private let theme: String
    private let format: AVAudioFormat
    private var synth: PS2Synth?
    private let mix = PS2Mix(frames: 4_096)
    private var master: Float = 1
    private var gain: Float = 0
    private var wanted = false
    private var ended = false
    private var queued = 0

    init(bios: PS2Bios, theme: String, format: AVAudioFormat) {
        (self.bios, self.theme, self.format) = (bios, theme, format)
        queue.async { self.prepare() }
    }

    func play() {
        queue.async {
            guard !self.wanted, !self.ended else { return }
            self.wanted = true
            ps2ModeLog("sound: the main menu plays \(self.theme)")
            self.fill()
        }
    }

    func hush() {
        queue.async { self.wanted = false }
    }

    func stop() {
        queue.async { (self.wanted, self.ended) = (false, true) }
    }

    private func prepare() {
        guard let hd = bios.resource("SNDIMAGE", "SNDBOOTH"), let bd = bios.resource("SNDIMAGE", "SNDBOOTB"),
              let sq = bios.resource("SNDIMAGE", theme) else { return }
        let song = PS2Song(sq)
        guard !song.notes.isEmpty else { return }
        // How loud it is: its first 30 seconds played through once, unheard.
        var probe = PS2Synth(song: song, programs: PS2Sound.programs(hd), bd: bd)
        synth = probe
        var peak: Float = 1e-4
        for _ in 0..<(30 * PS2Sound.rate / mix.frames) {
            probe.render(mix)
            peak = max(peak, mix.peak)
        }
        master = min(max(0.9 / peak, 0.25), 12)
    }

    /// Keeps three blocks queued until the music has faded out.
    private func fill() {
        while queued < 3, wanted || gain > 0, synth?.playing == true {
            guard let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(mix.frames)),
                  let channels = buffer.floatChannelData else { return }
            buffer.frameLength = AVAudioFrameCount(mix.frames)
            let loops = synth?.loopCount
            synth?.render(mix)
            if synth?.loopCount != loops { ps2ModeLog("sound: \(theme) goes back to its loop mark") }
            // A second and a half in or out.
            let step = (wanted ? 1 : -1) / (1.5 * Float(PS2Sound.rate))
            for i in 0..<mix.frames {
                gain = min(max(gain + step, 0), 1)
                channels[0][i] = tanh(mix.left[i] * master) * gain
                channels[1][i] = tanh(mix.right[i] * master) * gain
            }
            queued += 1
            node.scheduleBuffer(buffer, completionCallbackType: .dataConsumed) { [weak self] _ in
                guard let self else { return }
                queue.async {
                    self.queued -= 1
                    self.fill()
                }
            }
        }
    }
}
#endif
