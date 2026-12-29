// PS2Sound.swift — the PS2 menu's sequences and effects, synthesised from the BIOS's sound data
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// The BIOS sound driver is a port of Sony's PS1 sound library, so the data is that library's: SPU2
/// ADPCM sample bodies, a bank header of programs and tones, and MIDI-like sequences. Everything is
/// synthesised at 48 kHz stereo.
enum PS2Sound {
    static let rate = 48_000
    /// The driver keeps the PS1's pitch scale (0x1000 = 44.1 kHz) and converts every pitch to the
    /// SPU2's: a tone's root note, and an effect's stored pitch, play at 44.1 kHz.
    static let ps1Scale = 44_100.0 / 48_000.0

    final class Sample: Sendable {
        let pcm: [Float]
        /// Where a looped sample restarts; nil for a one-shot.
        let loop: Int?

        init(pcm: [Float], loop: Int?) {
            self.pcm = pcm
            self.loop = loop
        }
    }

    struct Tone {
        let root: Int, fine: Int, address: Int, adsr1: Int, adsr2: Int
        let volume: Int, pan: Int, keys: ClosedRange<Int>, reverb: Bool
    }

    struct Program {
        let volume: Int, pan: Int, tones: [Tone]
    }

    private static let coefficients = [(0, 0), (60, 0), (115, -52), (98, -55), (122, -60)]

    /// The ADPCM sample starting at byte `address`.
    static func decode(_ body: [UInt8], at address: Int) -> Sample {
        var out = [Float]()
        var s1 = 0, s2 = 0, loop: Int?
        var pos = address
        while pos + 16 <= body.count {
            let shift = Int(body[pos] & 15), filter = Int(body[pos] >> 4 & 7), flags = body[pos + 1]
            if flags & 4 != 0, loop == nil { loop = out.count }
            let (f0, f1) = filter < 5 ? coefficients[filter] : (0, 0)
            for k in 2..<16 {
                for nibble in [Int(body[pos + k] & 15), Int(body[pos + k] >> 4)] {
                    let raw = (nibble >= 8 ? nibble - 16 : nibble) << 12
                    let v = min(max((raw >> shift) + ((s1 * f0 + s2 * f1) >> 6), -32_768), 32_767)
                    (s2, s1) = (s1, v)
                    out.append(Float(v) / 32_768)
                }
            }
            pos += 16
            if flags & 1 != 0 { return Sample(pcm: out, loop: flags & 2 != 0 ? loop ?? 0 : nil) }
        }
        return Sample(pcm: out, loop: nil)
    }

    /// A music bank's programs: the table at the u32 at +0x10, program p's offset at table + 2 + 2p.
    static func programs(_ hd: [UInt8]) -> [Int: Program] {
        let table = PS2Bios.u32(hd, 0x10)
        var out: [Int: Program] = [:]
        for p in 0...PS2Bios.u16(hd, table) {
            let offset = PS2Bios.u16(hd, table + 2 + 2 * p)
            let base = table + offset
            guard offset != 0xFFFF, base + 8 <= hd.count else { continue }
            let tones = (0...Int(hd[base] & 0x7F)).compactMap { t -> Tone? in
                let r = base + 8 + 16 * t
                guard r + 16 <= hd.count, hd[r + 13] <= hd[r + 14] else { return nil }
                return Tone(
                    root: Int(hd[r + 2]), fine: Int(Int8(bitPattern: hd[r + 3])),
                    address: PS2Bios.u16(hd, r + 4) * 8,
                    adsr1: PS2Bios.u16(hd, r + 6), adsr2: PS2Bios.u16(hd, r + 8),
                    volume: Int(hd[r + 11]), pan: Int(hd[r + 12]),
                    keys: Int(hd[r + 13])...Int(hd[r + 14]), reverb: hd[r + 15] & 0x80 != 0
                )
            }
            out[p] = Program(volume: Int(hd[base + 1]), pan: Int(hd[base + 2]), tones: tones)
        }
        return out
    }

    static func panGains(_ pan: Int) -> (left: Float, right: Float) {
        let angle = Float(min(max(pan, 0), 127)) / 127 * (.pi / 2)
        return (cos(angle), sin(angle))
    }

    /// Effects from the SNDOSDD bank sounding together, each at its own level from the bank, so one
    /// stays as loud against another as on the console. The chunk offset at +0x2C points at {u32,
    /// u32 last index}; effects sit in 64-byte slots from chunk + 0x20, up to three 20-byte voices
    /// each {u16 vol L, u16 vol R, u16 pitch, u16, u16 ADSR1, u16 ADSR2, u16, u16 flags, u32 sample}.
    static func mixEffects(_ hd: [UInt8], _ bd: [UInt8], _ indices: [Int]) -> PS2Mix? {
        let chunk = PS2Bios.u32(hd, 0x2C)
        guard chunk > 0, chunk + 8 <= hd.count else { return nil }
        let mix = PS2Mix(frames: 2 * rate)
        var any = false
        for index in indices where index <= PS2Bios.u32(hd, chunk + 4) {
            for k in 0..<3 {
                let v = chunk + 0x20 + 64 * index + 20 * k
                guard v + 20 <= hd.count, hd[v..<(v + 20)].contains(where: { $0 != 0xFF }) else { continue }
                let sample = decode(bd, at: PS2Bios.u32(hd, v + 16))
                var voice = PS2Voice(
                    sample: sample, ratio: ps1Scale * Double(PS2Bios.u16(hd, v + 4)) / 4096,
                    left: Float(PS2Bios.u16(hd, v) & 0x7FFF) / 32_767,
                    right: Float(PS2Bios.u16(hd, v + 2) & 0x7FFF) / 32_767,
                    reverb: PS2Bios.u16(hd, v + 14) & 0x80 != 0,
                    adsr1: PS2Bios.u16(hd, v + 8), adsr2: PS2Bios.u16(hd, v + 10),
                    keyOff: sample.loop == nil ? mix.frames : rate * 3 / 10
                )
                voice.add(to: mix, from: 0, count: mix.frames)
                any = true
            }
        }
        guard any else { return nil }
        PS2Reverb().process(mix, level: 0.35, count: mix.frames)
        return mix
    }
}

/// A block of sound: the dry mix, and what goes to the reverb.
final class PS2Mix {
    let frames: Int
    let left, right, wetLeft, wetRight: UnsafeMutablePointer<Float>

    init(frames: Int) {
        self.frames = frames
        left = .allocate(capacity: frames * 4)
        right = left + frames
        wetLeft = right + frames
        wetRight = wetLeft + frames
        clear()
    }

    deinit { left.deallocate() }

    func clear() { left.update(repeating: 0, count: frames * 4) }

    var peak: Float { (0..<(frames * 2)).reduce(0) { max($0, abs(left[$1])) } }

    /// 16-bit interleaved stereo at `gain`, its silent tail cut.
    func pcm(gain: Float) -> [Int16] {
        var n = frames
        while n > 1, abs(left[n - 1]) * gain < 1e-4, abs(right[n - 1]) * gain < 1e-4 { n -= 1 }
        return [Int16](unsafeUninitializedCapacity: n * 2) { out, count in
            for i in 0..<n {
                out[i * 2] = Int16(min(max(left[i] * gain * 32_767, -32_768), 32_767))
                out[i * 2 + 1] = Int16(min(max(right[i] * gain * 32_767, -32_768), 32_767))
            }
            count = n * 2
        }
    }
}

/// A sounding tone: its sample read at `ratio` (1 = 48 kHz), its SPU envelope stepped a sample at a time.
struct PS2Voice {
    private let sample: PS2Sound.Sample
    private let ratio: Double, left: Float, right: Float, reverb: Bool
    private let adsr1: Int, adsr2: Int, keyOff: Int
    private(set) var done = false
    private var position = 0.0, age = 0
    private var level = 0, phase = Phase.attack, remaining = 0, delta = 0

    private enum Phase { case attack, decay, sustain, release }

    init(sample: PS2Sound.Sample, ratio: Double, left: Float, right: Float, reverb: Bool,
         adsr1: Int, adsr2: Int, keyOff: Int) {
        (self.sample, self.ratio, self.left, self.right) = (sample, ratio, left, right)
        (self.reverb, self.adsr1, self.adsr2, self.keyOff) = (reverb, adsr1, adsr2, keyOff)
    }

    mutating func add(to mix: PS2Mix, from start: Int, count: Int) {
        sample.pcm.withUnsafeBufferPointer { pcm in
            let length = pcm.count, span = sample.loop.map { max(1, length - $0) } ?? 0
            for o in start..<(start + count) {
                if done || length < 2 || (sample.loop == nil && position >= Double(length - 1)) {
                    done = true
                    return
                }
                var i = Int(position)
                let fraction = Float(position - Double(i))
                if let loop = sample.loop, i >= loop { i = loop + (i - loop) % span }
                let next = i + 1 < length ? i + 1 : sample.loop ?? length - 1
                let v = (pcm[i] * (1 - fraction) + pcm[next] * fraction) * envelope()
                mix.left[o] += v * left
                mix.right[o] += v * right
                if reverb {
                    mix.wetLeft[o] += v * left
                    mix.wetRight[o] += v * right
                }
                position += ratio
            }
        }
    }

    /// The envelope's level for this sample (0...1), then one sample on.
    private mutating func envelope() -> Float {
        if phase != .release, age >= keyOff { (phase, remaining) = (.release, 0) }
        if remaining <= 0 { nextStep() }
        let v = Float(level) / 32_767
        remaining -= 1
        if remaining <= 0 {
            level = min(max(level + delta, 0), 0x7FFF)
            switch phase {
            case .attack: if level >= 0x7FFF { phase = .decay }
            case .decay: if level <= ((adsr1 & 15) + 1) * 0x800 { phase = .sustain }
            case .sustain: break
            case .release: if level == 0 { done = true }
            }
        }
        age += 1
        return v
    }

    private mutating func nextStep() {
        let exponential: Bool, falling: Bool, shift: Int, step: Int
        switch phase {
        case .attack:
            (exponential, falling, shift, step) = (adsr1 >> 15 & 1 == 1, false, adsr1 >> 10 & 31, 7 - (adsr1 >> 8 & 3))
        case .decay:
            (exponential, falling, shift, step) = (true, true, adsr1 >> 4 & 15, -8)
        case .sustain:
            let down = adsr2 >> 14 & 1 == 1
            (exponential, falling, shift, step) = (
                adsr2 >> 15 & 1 == 1, down, adsr2 >> 8 & 31, down ? -8 + (adsr2 >> 6 & 3) : 7 - (adsr2 >> 6 & 3)
            )
        case .release:
            (exponential, falling, shift, step) = (adsr2 >> 5 & 1 == 1, true, adsr2 & 31, -8)
        }
        remaining = 1 << max(0, shift - 11)
        delta = step << max(0, 11 - shift)
        if exponential, !falling, level > 0x6000 { remaining *= 4 }
        // An arithmetic shift floors, as the SPU does.
        if exponential, falling { delta = (delta * level) >> 15 }
    }
}

/// A small Freeverb-style hall (comb and all-pass filters) that keeps its state from block to block.
final class PS2Reverb {
    private struct Line {
        var buffer: [Float], index = 0, store: Float = 0
        init(_ length: Int) { buffer = Array(repeating: 0, count: length * PS2Sound.rate / 44_100) }
    }

    private struct Side {
        var combs: [Line], passes: [Line]
        init(spread: Int) {
            combs = [1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116].map { Line($0 + spread) }
            passes = [556, 441, 341, 225].map { Line($0 + spread) }
        }

        mutating func run(_ input: UnsafeMutablePointer<Float>, into out: UnsafeMutablePointer<Float>, _ level: Float, _ count: Int) {
            var wet = [Float](repeating: 0, count: count)
            wet.withUnsafeMutableBufferPointer { wet in
                for k in combs.indices {
                    var (index, store) = (combs[k].index, combs[k].store)
                    combs[k].buffer.withUnsafeMutableBufferPointer { buffer in
                        for i in 0..<count {
                            let echo = buffer[index]
                            store = echo * 0.8 + store * 0.2
                            buffer[index] = input[i] * 0.015 + store * 0.86
                            index = index + 1 == buffer.count ? 0 : index + 1
                            wet[i] += echo
                        }
                    }
                    (combs[k].index, combs[k].store) = (index, store)
                }
                for k in passes.indices {
                    var index = passes[k].index
                    passes[k].buffer.withUnsafeMutableBufferPointer { buffer in
                        for i in 0..<count {
                            let echo = buffer[index]
                            buffer[index] = wet[i] + echo * 0.5
                            index = index + 1 == buffer.count ? 0 : index + 1
                            wet[i] = echo - wet[i]
                        }
                    }
                    passes[k].index = index
                }
                for i in 0..<count { out[i] += wet[i] * level }
            }
        }
    }

    private var left = Side(spread: 0), right = Side(spread: 23)

    /// Adds the hall's answer to what `mix` sends it into its dry sides.
    func process(_ mix: PS2Mix, level: Float, count: Int) {
        left.run(mix.wetLeft, into: mix.left, level, count)
        right.run(mix.wetRight, into: mix.right, level, count)
    }
}

/// A sequence (SSsq: ticks per quarter at +2, BPM at +4, 16 channel records of 16 bytes {0, channel,
/// program, volume, pan, ...} at +0x10, events at +0x110, each MIDI event followed by its delta-time;
/// FF 51 carries a 2-byte BPM, FF 2F ends) as notes in output samples.
struct PS2Song {
    struct Note {
        let start: Int, length: Int, key: Int, velocity: Int, program: Int, volume: Int, pan: Int
    }

    let notes: [Note]
    /// Where the song goes back to at its loop's end; nil if it does not loop.
    let loop: Range<Int>?
    let end: Int

    init(_ sq: [UInt8]) {
        let ticks = max(PS2Bios.u16(sq, 2), 1)
        var bpm = max(PS2Bios.u16(sq, 4), 1)
        var program = [Int](repeating: 0, count: 16), volume = [Int](repeating: 100, count: 16)
        var pan = [Int](repeating: 64, count: 16)
        for c in 0..<16 {
            let r = 0x10 + 16 * c, channel = PS2Bios.u8(sq, r + 1) & 15
            program[channel] = PS2Bios.u8(sq, r + 2)
            volume[channel] = PS2Bios.u8(sq, r + 3)
            pan[channel] = PS2Bios.u8(sq, r + 4)
        }
        func frame(_ seconds: Double) -> Int { Int(seconds * Double(PS2Sound.rate)) }
        // A key struck again while it still sounds sounds twice: the library gives each its own voice.
        var held: [Int: [(start: Double, velocity: Int, program: Int, volume: Int, pan: Int)]] = [:]
        var notes: [Note] = []
        func release(_ slot: Int, at t: Double) {
            for o in held.removeValue(forKey: slot) ?? [] {
                notes.append(Note(start: frame(o.start), length: frame(t - o.start), key: slot & 127,
                                  velocity: o.velocity, program: o.program, volume: o.volume, pan: o.pan))
            }
        }
        var loopStart = 0.0, loopEnd = 0.0, t = 0.0
        var pos = 0x110, status = 0
        // An hour is past any menu song: a damaged one ends there.
        song: while pos < sq.count, t < 3_600 {
            if sq[pos] >= 0x80 {
                status = Int(sq[pos])
                pos += 1
            }
            if status == 0xFF {
                // The end of the track (0x2F), and anything else but a tempo: the song ends there.
                guard PS2Bios.u8(sq, pos) == 0x51 else { break song }
                bpm = max(PS2Bios.u16(sq, pos + 1), 1)
                pos += 3
            } else {
                let kind = status & 0xF0, channel = status & 15, d0 = PS2Bios.u8(sq, pos) & 127
                let single = kind == 0xC0 || kind == 0xD0
                let d1 = single ? 0 : PS2Bios.u8(sq, pos + 1)
                pos += single ? 1 : 2
                switch (kind, d0) {
                case (0xC0, _): program[channel] = d0
                case (0xB0, 7): volume[channel] = d1
                case (0xB0, 10): pan[channel] = d1
                // The sound library's loop marks: 20 starts the loop, 30 ends it.
                case (0xB0, 99): if d1 == 20 { loopStart = t } else if d1 == 30 { loopEnd = t }
                case (0x90, _) where d1 > 0:
                    held[channel * 128 + d0, default: []].append((t, d1, program[channel], volume[channel], pan[channel]))
                case (0x80, _), (0x90, _): release(channel * 128 + d0, at: t)
                default: break
                }
            }
            var delta = 0
            while pos < sq.count {
                let c = Int(sq[pos])
                pos += 1
                delta = (delta << 7 | c & 0x7F) & 0xFFF_FFFF
                if c & 0x80 == 0 { break }
            }
            t += Double(delta) * 60 / Double(bpm * ticks)
        }
        for slot in held.keys.sorted() { release(slot, at: t) }
        self.notes = notes.sorted { $0.start < $1.start }
        loop = frame(loopEnd) > frame(loopStart) ? frame(loopStart)..<frame(loopEnd) : nil
        end = frame(t)
    }
}

/// A song played voice by voice: notes start as it reaches them, and it goes back to its loop mark at
/// the loop's end.
struct PS2Synth {
    private let song: PS2Song, programs: [Int: PS2Sound.Program], bd: [UInt8], loops: Bool
    private var samples: [Int: PS2Sound.Sample] = [:]
    private var voices: [PS2Voice] = []
    private var time = 0, next = 0
    private let reverb = PS2Reverb()
    private(set) var loopCount = 0

    init(song: PS2Song, programs: [Int: PS2Sound.Program], bd: [UInt8], loops: Bool = true) {
        (self.song, self.programs, self.bd, self.loops) = (song, programs, bd, loops)
    }

    /// False once a song with no loop has played out.
    var playing: Bool { (loops && song.loop != nil) || time <= song.end + 8 * PS2Sound.rate }

    mutating func render(_ mix: PS2Mix) {
        mix.clear()
        var done = 0
        while done < mix.frames {
            while next < song.notes.count, song.notes[next].start <= time {
                start(song.notes[next])
                next += 1
            }
            var span = mix.frames - done
            if next < song.notes.count { span = min(span, song.notes[next].start - time) }
            if loops, let loop = song.loop { span = min(span, max(1, loop.upperBound - time)) }
            for i in voices.indices { voices[i].add(to: mix, from: done, count: span) }
            voices.removeAll { $0.done }
            time += span
            done += span
            if loops, let loop = song.loop, time >= loop.upperBound {
                time = loop.lowerBound
                next = song.notes.firstIndex { $0.start >= loop.lowerBound } ?? song.notes.count
                loopCount += 1
            }
        }
        reverb.process(mix, level: 0.45, count: mix.frames)
    }

    private mutating func start(_ note: PS2Song.Note) {
        guard let program = programs[note.program] else { return }
        for tone in program.tones where tone.keys.contains(note.key) {
            let sample = samples[tone.address] ?? PS2Sound.decode(bd, at: tone.address)
            samples[tone.address] = sample
            let semitones = Double(note.key - tone.root) + Double(tone.fine) / 128
            let gain = [note.velocity, tone.volume, program.volume, note.volume].reduce(Float(1)) { $0 * Float($1) / 127 }
            let pan = PS2Sound.panGains(tone.pan - 64 + program.pan - 64 + note.pan)
            voices.append(PS2Voice(
                sample: sample, ratio: PS2Sound.ps1Scale * pow(2, semitones / 12),
                left: pan.left * gain, right: pan.right * gain, reverb: tone.reverb,
                adsr1: tone.adsr1, adsr2: tone.adsr2, keyOff: note.length
            ))
        }
    }

    /// The boot's music (SNDBOOTS), which plays once, rendered whole with its loudest moment at 0.9.
    static func bootMusic(_ bios: PS2Bios) -> [Int16]? {
        guard let hd = bios.resource("SNDIMAGE", "SNDBOOTH"), let bd = bios.resource("SNDIMAGE", "SNDBOOTB"),
              let sq = bios.resource("SNDIMAGE", "SNDBOOTS") else { return nil }
        let song = PS2Song(sq)
        // The boot's song is seconds long; a minute is past it, and keeps a damaged one's memory small.
        guard !song.notes.isEmpty, song.end < 60 * PS2Sound.rate else { return nil }
        var synth = PS2Synth(song: song, programs: PS2Sound.programs(hd), bd: bd, loops: false)
        let mix = PS2Mix(frames: song.end + 6 * PS2Sound.rate)
        synth.render(mix)
        return mix.pcm(gain: 0.9 / max(mix.peak, 1e-6))
    }
}
#endif
