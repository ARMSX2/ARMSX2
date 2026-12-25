// PS2History.swift — the games started, kept as the PS2 keeps its play history
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// The console's play history, which its startup builds the towers from: up to 21 games and how many
/// times each was started, laid out as the BIOS keeps the history file in a memory card's system
/// folder. 22 bytes a game: its boot file's name ("SLUS_209.09"), its starts, which of its six towers
/// stand (a bit each), the one still growing, and the date it was last started.
struct PS2History {
    struct Entry {
        /// 127 at most, 63 once all six towers stand.
        let count: Int
        let towers: Int
        /// 7 when none is.
        let growing: Int
    }

    private static let places = 21, size = 22
    static let key = "ps2.history"
    private static let recentKey = "ps2.recentGames"

    private(set) var data: [UInt8]

    init(data: Data?) {
        self.data = data.flatMap { $0.count == Self.places * Self.size ? Array($0) : nil }
            ?? Array(repeating: 0, count: Self.places * Self.size)
    }

    /// The first history: the fullest of a card's own, one for each region's system folder; nil when none holds a game.
    init?(card histories: [[UInt8]]) {
        let read = histories.filter { $0.count >= Self.places * Self.size }.map { Self(data: Data($0.prefix(Self.places * Self.size))) }
        guard let fullest = read.max(by: { $0.games < $1.games }), fullest.games > 0 else { return nil }
        self = fullest
    }

    /// The first history with none on a card: the games the core has timed, as the console would have counted
    /// them, a start for each hour of play. `times` is the core's playtime.dat: a serial, seconds, the last day.
    init(playTimes times: String) {
        self.init(data: nil)
        let played = times.split(whereSeparator: \.isNewline).compactMap { line -> (serial: String, seconds: Int, last: Int)? in
            let words = line.split(separator: " ")
            guard words.count == 3, let seconds = Int(words[1]), seconds > 0, let last = Int(words[2]), Self.bootName(String(words[0])) != nil else { return nil }
            return (String(words[0]), seconds, last)
        }.sorted { $0.seconds > $1.seconds }.prefix(Self.places)
        // The oldest first, so the places fill as they would have.
        for game in played.sorted(by: { $0.last < $1.last }) {
            for _ in 0..<min(1 + game.seconds / 3_600, 63) { add(serial: game.serial, date: Date(timeIntervalSince1970: Double(game.last))) }
        }
    }

    private var games: Int { starts.filter { data[$0] != 0 }.count }

    /// The 21 places in order, nil where no game is.
    var entries: [Entry?] {
        starts.map { o in
            data[o] == 0 ? nil : Entry(count: Int(data[o + 16]), towers: Int(data[o + 17]), growing: Int(data[o + 18]))
        }
    }

    /// Counts a game the app started, in the saved history.
    @MainActor static func record(serial: String) {
        var history = saved()
        history.add(serial: serial)
        UserDefaults.standard.set(Data(history.data), forKey: key)
        let plain = serial.uppercased().filter { $0.isLetter || $0.isNumber }
        UserDefaults.standard.set(Array(([plain] + recentSerials().filter { $0 != plain }).prefix(200)), forKey: recentKey)
    }

    /// The games started, the latest first, as "SLUS20909". The console's history holds only the day.
    static func recentSerials() -> [String] { UserDefaults.standard.stringArray(forKey: recentKey) ?? [] }

    /// The console's own bookkeeping, as its OSD does it on every boot: a game already there is counted
    /// again, and on its 14th start and every tenth after it a new tower of its six is set going, at
    /// random among those not yet standing; a new game takes an empty place at random, or the place of
    /// the game started least (of those, the longest ago).
    mutating func add(serial: String, date: Date = Date()) {
        guard let name = Self.bootName(serial) else { return }
        let day = Self.stamp(date)
        if let o = starts.first(where: { Array(data[$0..<($0 + 16)]) == name }) {
            let towers = data[o + 17], count = Int(data[o + 16])
            if towers & 0x3F == 0x3F {
                data[o + 16] = UInt8(min(count + 1, 0x3F))
                if count >= 0x3F { data[o + 18] = 7 }
            } else {
                let count = min(count + 1, 0x7F)
                if count >= 14, (count - 14) % 10 == 0, let next = (0..<6).filter({ towers >> $0 & 1 == 0 }).randomElement() {
                    data[o + 18] = UInt8(next)
                    data[o + 17] = towers | 1 << next
                }
                data[o + 16] = UInt8(count)
            }
            (data[o + 20], data[o + 21]) = day
            return
        }
        // Every place holding a game whose towers all stand: the console adds no more.
        guard starts.contains(where: { data[$0 + 18] != 7 }) else { return }
        let least = starts.min {
            (data[$0 + 16], data[$0 + 21], data[$0 + 20]) < (data[$1 + 16], data[$1 + 21], data[$1 + 20])
        }
        guard let o = starts.filter({ data[$0] == 0 }).randomElement() ?? least else { return }
        data.replaceSubrange(o..<(o + Self.size), with: name + [1, 1, 0, 0, day.0, day.1])
    }

    private var starts: [Int] { (0..<Self.places).map { $0 * Self.size } }

    /// "SLUS-20909" as the disc's boot file names it, "SLUS_209.09", in 16 bytes; nil for anything else.
    static func bootName(_ serial: String) -> [UInt8]? {
        guard let match = serial.uppercased().wholeMatch(of: /([A-Z]{4})[-_]?(\d{3})\.?(\d{2})/) else { return nil }
        let name = Array("\(match.1)_\(match.2).\(match.3)".utf8)
        return name + Array(repeating: 0, count: 16 - name.count)
    }

    /// The day as the console stamps it: years since 2000, the month and the day in 16 bits.
    private static func stamp(_ date: Date) -> (UInt8, UInt8) {
        let day = Calendar(identifier: .gregorian).dateComponents([.year, .month, .day], from: date)
        let value = ((day.year ?? 2_000) - 2_000) << 9 + (day.month ?? 1) << 5 + (day.day ?? 1)
        return (UInt8(truncatingIfNeeded: value), UInt8(truncatingIfNeeded: value >> 8))
    }
}
#endif
