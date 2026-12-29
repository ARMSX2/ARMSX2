// PS2Midi.swift — MIDI files and old ringtones for PS2 Mode's CD player, iOS having no instruments of its own
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// A song as notes, from a MIDI file or a ringtone.
struct PS2Midi {
    struct Note: Equatable {
        var start: Double, length: Double
        var key: Int, velocity: Int
        var channel = 0, program = 80
        /// 0...1, and from left to right.
        var volume = 0.8, pan = 0.5
    }

    static let types = ["mid", "midi", "xmf", "mxmf", "rtttl", "rtx", "ota", "imy"]
    static func plays(_ url: URL) -> Bool { types.contains(url.pathExtension.lowercased()) }

    private(set) var notes: [Note] = []
    /// Per channel, the seconds from which it plays that many semitones higher.
    private(set) var bends: [Int: [(at: Double, by: Double)]] = [:]

    /// nil when there is nothing in it to play.
    init?(_ data: Data, type: String) {
        // A real ringtone is far shorter, and a long made-up one takes minutes to read.
        let bytes = [UInt8](data.prefix(1 << 14))
        switch type.lowercased() {
        case "rtttl", "rtx": readRtttl(String(decoding: bytes, as: UTF8.self))
        case "imy": readIMelody(String(decoding: bytes, as: UTF8.self))
        case "ota": readNokia(bytes)
        default:
            // An XMF or RMID holds the MIDI file as it is; a packed one is not opened.
            guard let at = data.range(of: Data("MThd".utf8))?.lowerBound else { return nil }
            readMidi([UInt8](data[at...].prefix(1 << 24)))
        }
        // Nobody's song lasts longer, but a broken file's might.
        notes = Array(notes.filter { $0.length > 0 && $0.start < 3600 && (0...127).contains($0.key) }.sorted { $0.start < $1.start }.prefix(200_000))
        if notes.isEmpty { return nil }
    }

    // MARK: MIDI

    private mutating func readMidi(_ bytes: [UInt8]) {
        func number(_ at: Int, _ count: Int) -> Int { at + count <= bytes.count ? bytes[at..<at + count].reduce(0) { $0 << 8 | Int($1) } : 0 }
        struct Event { var tick: Int, order: Int, status: UInt8, a: Int, b: Int }
        var events: [Event] = [], at = 8 + number(4, 4)
        let division = number(12, 2)
        while at + 8 <= bytes.count {
            let end = min(at + 8 + number(at + 4, 4), bytes.count), isTrack = bytes[at..<at + 4].elementsEqual("MTrk".utf8)
            var next = at + 8, tick = 0, running: UInt8 = 0
            at = end
            func byte() -> Int {
                guard next < end else { return 0 }
                next += 1
                return Int(bytes[next - 1])
            }
            func length() -> Int {
                var value = 0
                for _ in 0..<4 {
                    let part = byte()
                    value = value << 7 | part & 0x7F
                    if part < 0x80 { break }
                }
                return value
            }
            while isTrack, next < end, events.count < 2_000_000 {
                tick += length()
                guard next < end else { break }
                // Left out, it is the last channel's own.
                let status = bytes[next] >= 0x80 ? UInt8(byte()) : running
                if status < 0xF0 { running = status }
                switch status {
                case 0xFF:
                    let kind = byte(), size = length()
                    if kind == 0x51, size == 3 { events.append(Event(tick: tick, order: events.count, status: 0xFF, a: number(next, 3), b: 0)) }
                    next = kind == 0x2F ? end : min(next + size, end)
                case 0xF0, 0xF7:
                    let size = length()
                    next = min(next + size, end)
                case 0x80...0xEF:
                    let a = byte() & 0x7F
                    events.append(Event(tick: tick, order: events.count, status: status, a: a, b: (0xC0...0xDF).contains(status) ? 0 : byte() & 0x7F))
                // Not one a file may hold: what follows can't be read either.
                default: next = end
                }
            }
        }
        events.sort { ($0.tick, $0.order) < ($1.tick, $1.order) }

        struct Channel { var program = 0, volume = 100, expression = 127, pan = 64, isHeld = false, range = 2.0, rpn = 0x3FFF; var down: [Int: Int] = [:], held: [Int] = [] }
        var channels = Array(repeating: Channel(), count: 16), time = 0.0, last = 0
        // A negative division counts film frames instead of beats.
        let isFilm = division & 0x8000 != 0, perFrame = Double(max(division & 0xFF, 1))
        var perTick = isFilm ? 1 / (Double(256 - division >> 8) * perFrame) : 0.5 / Double(max(division, 1))
        for event in events {
            time += Double(event.tick - last) * perTick
            last = event.tick
            if event.status == 0xFF {
                if !isFilm { perTick = Double(max(event.a, 1)) / 1_000_000 / Double(max(division, 1)) }
                continue
            }
            let index = Int(event.status & 0x0F)
            // A drum is often let go of at once, and still sounds.
            func end(_ note: Int) { notes[note].length = max(time - notes[note].start, 0.02) }
            func release(_ key: Int) {
                guard let note = channels[index].down.removeValue(forKey: key) else { return }
                if channels[index].isHeld { channels[index].held.append(note) } else { end(note) }
            }
            func letGo() {
                channels[index].held.forEach(end)
                channels[index].held = []
            }
            switch event.status & 0xF0 {
            case 0x90 where event.b > 0:
                release(event.a)
                let channel = channels[index]
                channels[index].down[event.a] = notes.count
                notes.append(Note(start: time, length: 0, key: event.a, velocity: event.b, channel: index, program: channel.program,
                                  volume: Double(channel.volume * channel.expression) / 16129, pan: Double(channel.pan) / 127))
            case 0x80, 0x90: release(event.a)
            case 0xC0: channels[index].program = event.a
            case 0xE0: bends[index, default: []].append((time, (Double(event.b << 7 | event.a) - 8192) / 8192 * channels[index].range))
            case 0xB0:
                switch event.a {
                case 6: if channels[index].rpn == 0 { channels[index].range = Double(event.b) }
                case 7: channels[index].volume = event.b
                case 10: channels[index].pan = event.b
                case 11: channels[index].expression = event.b
                case 64:
                    channels[index].isHeld = event.b >= 64
                    if event.b < 64 { letGo() }
                case 98, 99: channels[index].rpn = 0x3FFF
                case 100: channels[index].rpn = channels[index].rpn & 0x3F80 | event.b
                case 101: channels[index].rpn = channels[index].rpn & 0x7F | event.b << 7
                case 120, 123:
                    channels[index].isHeld = false
                    letGo()
                    Array(channels[index].down.keys).forEach(release)
                default: break
                }
            default: break
            }
        }
        // Never let go of: they end with the song.
        for channel in channels { for note in channel.held + channel.down.values { notes[note].length = max(time - notes[note].start, 0.1) } }
    }

    // MARK: Ringtones

    /// Adds a ringtone's next note, or its silence without a key.
    private mutating func ring(_ key: Int?, for length: Double, at time: inout Double, volume: Double = 0.8) {
        // A short gap, or two of the same sound as one.
        if let key { notes.append(Note(start: time, length: length * 0.92, key: key, velocity: 100, volume: volume)) }
        time += length
    }

    /// "Name:d=4,o=6,b=63:8c,d#5.,p"; RTX is the same with more in the middle.
    private mutating func readRtttl(_ text: String) {
        let parts = text.split(separator: ":", omittingEmptySubsequences: false)
        guard parts.count >= 3 else { return }
        var length = 4, octave = 6, tempo = 63, time = 0.0
        for setting in parts[1].lowercased().filter({ !$0.isWhitespace }).split(separator: ",") {
            let pair = setting.split(separator: "=")
            guard pair.count == 2, let value = Int(pair[1]), value > 0 else { continue }
            switch pair[0] {
            case "d": length = value
            case "o": octave = value
            case "b": tempo = value
            default: break
            }
        }
        for item in parts[2].lowercased().split(separator: ",") {
            guard let match = item.filter({ !$0.isWhitespace }).wholeMatch(of: /([0-9]*)([a-hp])([#_]?)(\.?)([0-9]?)(\.?).*/) else { continue }
            let of = min(max(Int(match.1) ?? length, 1), 64), isDotted = !match.4.isEmpty || !match.6.isEmpty
            let steps: [Substring: Int] = ["c": 0, "d": 2, "e": 4, "f": 5, "g": 7, "a": 9, "b": 11, "h": 11]
            let key = steps[match.2].map { $0 + (match.3.isEmpty ? 0 : 1) + 12 * (min(Int(match.5) ?? octave, 9) + 1) }
            ring(key, for: 240 / Double(min(max(tempo, 10), 999)) / Double(of) * (isDotted ? 1.5 : 1), at: &time)
        }
    }

    /// "MELODY:*4c2#d3(e3r4@2)" with its BEAT and VOLUME on lines of their own.
    private mutating func readIMelody(_ text: String) {
        var tempo = 120, volume = 7, melody = ""
        // A long line goes on in the next, behind a space.
        for line in text.replacing(/\R[ \t]/, with: "").split(whereSeparator: \.isNewline) {
            let pair = line.split(separator: ":", maxSplits: 1)
            guard pair.count == 2 else { continue }
            switch pair[0].uppercased() {
            case "BEAT": tempo = Int(pair[1].filter(\.isNumber)) ?? tempo
            case "VOLUME": volume = min(Int(pair[1].filter(\.isNumber)) ?? volume, 15)
            case "MELODY": melody = pair[1].lowercased()
            default: break
            }
        }
        // Each repeat written out; one without an end plays twice.
        while let match = melody.firstMatch(of: /\(([^()]*?)(?:@([0-9]+)[^()]*)?\)/), melody.utf8.count < 100_000 {
            let times = match.2.flatMap { Int($0) } ?? 2
            melody.replaceSubrange(match.range, with: String(repeating: String(match.1), count: min(max(times == 0 ? 2 : times, 1), 32)))
        }
        var octave = 4, time = 0.0
        let steps: [Substring: Int] = ["c": 0, "d": 2, "e": 4, "f": 5, "g": 7, "a": 9, "b": 11]
        for match in melody.matches(of: /led(?:on|off)|vibe(?:on|off)|back(?:on|off)|v([0-9]+)|v([+-])|\*([0-8])|([#&]?)([a-gr])([0-5])([.:;]?)/) {
            if let level = match.1 { volume = min(Int(level) ?? volume, 15) }
            if let step = match.2 { volume += step == "+" ? 1 : -1 }
            volume = min(max(volume, 0), 15)
            if let digit = match.3 { octave = Int(digit) ?? octave }
            guard let name = match.5, let digit = match.6, let of = Int(digit) else { continue }
            let more = match.7 == "." ? 1.5 : match.7 == ":" ? 1.75 : match.7 == ";" ? 2.0 / 3 : 1
            // Octave 0's A is 55 Hz.
            let key = steps[name].map { $0 + (match.4 == "#" ? 1 : match.4 == "&" ? -1 : 0) + 12 * (octave + 2) }
            ring(volume == 0 ? nil : key, for: 240 / Double(min(max(tempo, 25), 900)) / Double(1 << of) * more, at: &time, volume: Double(volume) / 15)
        }
    }

    /// Nokia's Smart Messaging ringtone, packed bit by bit.
    private mutating func readNokia(_ bytes: [UInt8]) {
        var bit = 0
        func take(_ count: Int) -> Int {
            var value = 0
            for _ in 0..<count {
                value = value << 1 | (bit / 8 < bytes.count ? Int(bytes[bit / 8] >> (7 - bit % 8)) & 1 : 0)
                bit += 1
            }
            return value
        }
        let parts = take(8)
        guard parts > 0 else { return }
        for _ in 0..<parts {
            bit = (bit + 7) / 8 * 8
            let command = take(7)
            if command == 0b0011101 { break }
            guard command == 0b0100101 || command == 0b0100010 else { return }
        }
        guard take(3) == 1 else { return }
        bit += take(4) * 8
        let tempos = [25, 28, 31, 35, 40, 45, 50, 56, 63, 70, 80, 90, 100, 112, 125, 140, 160, 180, 200, 225, 250, 285, 320, 355, 400, 450, 500, 565, 635, 715, 800, 900]
        var patterns: [Int: Int] = [:], tempo = 63, scale = 1, volume = 7, time = 0.0
        for _ in 0..<take(8) {
            guard take(3) == 0, bit / 8 < bytes.count else { return }
            let name = take(2), loops = take(4), count = take(8), here = bit
            // Without instructions of its own it plays the pattern of that name again.
            var from = here, size = count
            if count == 0 {
                guard let known = patterns[name] else { continue }
                from = known
                bit = from - 8
                size = take(8)
            } else {
                patterns[name] = here
            }
            // 15 is for ever.
            for _ in 0...(loops == 15 ? 1 : loops) {
                bit = from
                for _ in 0..<size {
                    switch take(3) {
                    case 1:
                        let step = take(4), of = min(take(3), 5), more = [1, 1.5, 1.75, 2.0 / 3][take(2)]
                        ring((1...12).contains(step) && volume > 0 ? step - 1 + 12 * (scale + 5) : nil, for: 240 / Double(tempo) / Double(1 << of) * more,
                             at: &time, volume: Double(volume) / 15)
                    case 2: scale = take(2)
                    case 3: _ = take(2)
                    case 4: tempo = tempos[take(5)]
                    case 5: volume = take(4)
                    default: return
                    }
                }
            }
            if count == 0 { bit = here }
        }
    }

    // MARK: Its sound

    static let rate = 44100

    /// One of the kinds of instrument: how loud each overtone is, and how a note starts, fades and ends, in seconds.
    private struct Voice { var tones: [Float], attack: Float, fade: Float, stays: Float, release: Float }
    private static func voice(_ program: Int) -> Voice {
        switch program {
        case 0..<8: Voice(tones: [1, 0.5, 0.28, 0.2, 0.1, 0.07, 0.04], attack: 0.003, fade: 1.1, stays: 0, release: 0.12)
        case 8..<16: Voice(tones: [1, 0, 0, 0.55, 0, 0, 0, 0, 0, 0.15], attack: 0.001, fade: 0.7, stays: 0, release: 0.4)
        case 16..<24: Voice(tones: [1, 0.8, 0.5, 0.4, 0, 0.25, 0, 0.3], attack: 0.01, fade: 1, stays: 1, release: 0.05)
        case 24..<32: Voice(tones: [1, 0.7, 0.55, 0.3, 0.22, 0.12, 0.1, 0.05], attack: 0.002, fade: program > 28 ? 2.5 : 0.7, stays: program > 28 ? 0.3 : 0, release: 0.08)
        case 32..<40: Voice(tones: [1, 0.6, 0.35, 0.18, 0.08], attack: 0.004, fade: 0.9, stays: 0.15, release: 0.06)
        case 45...47: Voice(tones: [1, 0.4, 0.15], attack: 0.002, fade: 0.35, stays: 0, release: 0.2)
        case 40..<56: Voice(tones: [1, 0.55, 0.4, 0.28, 0.2, 0.14, 0.1, 0.07], attack: 0.07, fade: 1, stays: 0.9, release: 0.22)
        case 56..<64: Voice(tones: [1, 0.85, 0.7, 0.5, 0.35, 0.22, 0.14, 0.08], attack: 0.03, fade: 0.4, stays: 0.75, release: 0.08)
        case 64..<72: Voice(tones: [1, 0.15, 0.6, 0.12, 0.35, 0.08, 0.16], attack: 0.025, fade: 0.5, stays: 0.8, release: 0.07)
        case 72..<80: Voice(tones: [1, 0.22, 0.07], attack: 0.04, fade: 0.5, stays: 0.85, release: 0.08)
        case 80..<88: Voice(tones: [1, 0, 0.33, 0, 0.2, 0, 0.14, 0, 0.11], attack: 0.004, fade: 0.6, stays: 0.7, release: 0.05)
        case 88..<104: Voice(tones: [1, 0.4, 0.3, 0.12, 0.1], attack: 0.18, fade: 1.5, stays: 0.8, release: 0.5)
        default: Voice(tones: [1, 0.5, 0.35, 0.15, 0.1], attack: 0.002, fade: 0.5, stays: 0.1, release: 0.1)
        }
    }

    /// Writes it as a WAV; false when stopped or it can't be written.
    func write(to url: URL) -> Bool {
        let tail = 1.0, frames = Int(((notes.map { $0.start + min($0.length, 600) }.max() ?? 0) + tail) * Double(Self.rate))
        guard FileManager.default.createFile(atPath: url.path, contents: nil), let file = try? FileHandle(forWritingTo: url) else { return false }
        defer { try? file.close() }
        func little(_ value: Int, _ count: Int) -> [UInt8] { (0..<count).map { UInt8(truncatingIfNeeded: value >> (8 * $0)) } }
        let header = Array("RIFF".utf8) + little(36 + frames * 4, 4) + Array("WAVEfmt ".utf8) + little(16, 4) + little(1, 2) + little(2, 2)
            + little(Self.rate, 4) + little(Self.rate * 4, 4) + little(4, 2) + little(16, 2) + Array("data".utf8) + little(frames * 4, 4)
        var synth = Synth(notes: notes, bends: bends), done = 0
        do {
            try file.write(contentsOf: Data(header))
            while done < frames {
                if Task.isCancelled { return false }
                let count = min(Self.rate, frames - done)
                let sound = synth.next(count)
                try file.write(contentsOf: sound.withUnsafeBytes { Data($0) })
                done += count
            }
        } catch { return false }
        return true
    }

    private struct Synth {
        private struct Playing { var note: Note, voice: Voice, table: Int, phase: Float = 0, age = 0, left: Float, right: Float, low: Float = 0 }

        private let notes: [Note], bends: [Int: [(at: Double, by: Double)]]
        private var upcoming = 0, playing: [Playing] = [], now = 0, noise: UInt32 = 0x2545F491
        /// One turn of each sound, with fewer overtones the higher it plays: above half the rate they would sound false.
        private var tables: [[Float]] = [], known: [[Int]: Int] = [:]
        private static let size = 1024, step = 64, most = 64

        init(notes: [Note], bends: [Int: [(at: Double, by: Double)]]) { (self.notes, self.bends) = (notes, bends) }

        private mutating func table(_ voice: Voice, _ program: Int, _ key: Int) -> Int {
            let pitch = 440 * pow(2, (Double(key) - 69 + 2) / 12), fits = min(max(Int(20000 / pitch), 1), voice.tones.count)
            if let at = known[[program, fits]] { return at }
            let tones = voice.tones.prefix(fits), loudest = voice.tones.reduce(0, +)
            // One more at the end, to blend into.
            tables.append((0...Self.size).map { i in
                tones.enumerated().reduce(Float(0)) { $0 + $1.element * sin(Float(i) / Float(Self.size) * 2 * .pi * Float($1.offset + 1)) } / loudest * 1.6
            })
            known[[program, fits]] = tables.count - 1
            return tables.count - 1
        }

        private func bend(_ channel: Int, _ time: Double) -> Double {
            guard let list = bends[channel] else { return 0 }
            var low = 0, high = list.count
            while low < high {
                let middle = (low + high) / 2
                if list[middle].at <= time { low = middle + 1 } else { high = middle }
            }
            return low > 0 ? list[low - 1].by : 0
        }

        /// The next `count` samples of both sides.
        mutating func next(_ count: Int) -> [Int16] {
            var mix = [Float](repeating: 0, count: count * 2), at = 0
            let rate = Float(PS2Midi.rate)
            while at < count {
                let size = min(Self.step, count - at), time = Double(now) / Double(PS2Midi.rate)
                while upcoming < notes.count, notes[upcoming].start <= time {
                    let note = notes[upcoming], voice = PS2Midi.voice(note.program)
                    upcoming += 1
                    // The one that has sounded longest makes room.
                    if playing.count >= Self.most { playing.removeFirst() }
                    let loud = Float(pow(Double(note.velocity) / 127, 1.4) * note.volume * 0.24)
                    playing.append(Playing(note: note, voice: voice, table: note.channel == 9 ? 0 : table(voice, note.program, note.key),
                                           left: loud * Float((1 - note.pan).squareRoot() * 1.41), right: loud * Float(note.pan.squareRoot() * 1.41)))
                }
                mix.withUnsafeMutableBufferPointer { mix in
                    for i in playing.indices {
                        var sound = playing[i]
                        if sound.note.channel == 9 {
                            drum(&sound, mix, at, size, rate)
                        } else {
                            let pitch = 440 * pow(2, (Double(sound.note.key) - 69 + bend(sound.note.channel, time)) / 12)
                            tone(&sound, Float(pitch) / rate, mix, at, size, rate)
                        }
                        playing[i] = sound
                    }
                }
                playing.removeAll { $0.age < 0 }
                at += size
                now += size
            }
            // Loud parts bend instead of breaking.
            return mix.map { Int16(min(max($0 / (1 + abs($0)) * 1.35, -1), 1) * 32767) }
        }

        private func level(_ voice: Voice, _ age: Float, _ length: Float) -> Float {
            func held(_ age: Float) -> Float {
                age < voice.attack ? age / voice.attack : voice.stays + (1 - voice.stays) * exp(-(age - voice.attack) / voice.fade * 2)
            }
            return age < length ? held(age) : held(length) * exp(-(age - length) / voice.release * 4)
        }

        private func tone(_ sound: inout Playing, _ turn: Float, _ mix: UnsafeMutableBufferPointer<Float>, _ at: Int, _ size: Int, _ rate: Float) {
            let length = Float(sound.note.length), from = level(sound.voice, Float(sound.age) / rate, length)
            let to = level(sound.voice, Float(sound.age + size) / rate, length), rise = (to - from) / Float(size)
            var phase = sound.phase, loud = from
            tables[sound.table].withUnsafeBufferPointer { table in
                for i in at..<at + size {
                    let place = phase * Float(Self.size), index = Int(place), part = place - Float(index)
                    let value = (table[index] + (table[index + 1] - table[index]) * part) * loud
                    mix[2 * i] += value * sound.left
                    mix[2 * i + 1] += value * sound.right
                    loud += rise
                    phase += turn
                    if phase >= 1 { phase -= phase.rounded(.down) }
                }
            }
            sound.phase = phase
            sound.age += size
            if to < 0.0005, Float(sound.age) / rate > sound.voice.attack { sound.age = -1 }
        }

        /// The drums are noise, a falling tone, or both.
        private mutating func drum(_ sound: inout Playing, _ mix: UnsafeMutableBufferPointer<Float>, _ at: Int, _ size: Int, _ rate: Float) {
            // How low the tone starts and ends, how much of it, of noise, how fast both fade, how bright the noise is.
            let kind: (from: Float, to: Float, tone: Float, noise: Float, fade: Float, bright: Float) = switch sound.note.key {
            case 35, 36: (150, 45, 2.2, 0.1, 0.12, 0.3)
            case 37, 38, 40: (240, 170, 0.7, 1, 0.09, 0.7)
            case 39: (0, 0, 0, 1.1, 0.08, 0.6)
            case 42, 44, 69, 70: (0, 0, 0, 0.5, 0.025, 1)
            case 46: (0, 0, 0, 0.5, 0.18, 1)
            case 49, 52, 55, 57: (0, 0, 0, 0.8, 0.6, 0.9)
            case 51, 53, 59: (0, 0, 0, 0.35, 0.35, 1)
            case 41, 43, 45, 47, 48, 50: (Float(sound.note.key - 38) * 14 + 90, Float(sound.note.key - 38) * 9 + 55, 1.6, 0.12, 0.17, 0.4)
            default: (Float(sound.note.key) * 9, Float(sound.note.key) * 8, 1, 0.1, 0.06, 0.5)
            }
            let fade = exp(-1 / (kind.fade * rate)), sweep = exp(-1 / (0.03 * rate))
            var loud = exp(-Float(sound.age) / (kind.fade * rate)), fall = exp(-Float(sound.age) / (0.03 * rate))
            for i in at..<at + size {
                noise ^= noise << 13
                noise ^= noise >> 17
                noise ^= noise << 5
                let white = Float(noise) / Float(UInt32.max) * 2 - 1
                sound.low += (white - sound.low) * 0.25
                let hiss = white * kind.bright + sound.low * (1 - kind.bright) - sound.low * kind.bright
                let value = (sin(sound.phase * 2 * .pi) * kind.tone + hiss * kind.noise) * loud
                mix[2 * i] += value * sound.left
                mix[2 * i + 1] += value * sound.right
                sound.phase += (kind.to + (kind.from - kind.to) * fall) / rate
                if sound.phase >= 1 { sound.phase -= 1 }
                loud *= fade
                fall *= sweep
            }
            sound.age += size
            if loud < 0.0005 { sound.age = -1 }
        }
    }
}
#endif
