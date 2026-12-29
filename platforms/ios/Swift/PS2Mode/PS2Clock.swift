// PS2Clock.swift — PS2 Mode's clock and how it writes times and dates
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// Time Notation, Date Notation and Clock Adjustment as the console's System Configuration sets them;
/// until they are set, as the device does. The clock set runs on as its difference from the device's.
@MainActor
enum PS2Clock {
    enum Order: Int { case yearFirst, monthFirst, dayFirst }
    enum Field { case year, month, day, hour, minute }

    private static let defaults = UserDefaults.standard
    private static let timeKey = "ps2.timeNotation", dateKey = "ps2.dateNotation"
    private static let offsetKey = "ps2.clockOffset", deviceKey = "ps2.deviceTime"

    /// The date and time being set in Clock Adjustment, which every clock shows standing still.
    static var editing: Date?

    static var is24Hour: Bool {
        get {
            defaults.object(forKey: timeKey) as? Bool
                ?? !(DateFormatter.dateFormat(fromTemplate: "j", options: 0, locale: .current) ?? "H").contains("a")
        }
        set { defaults.set(newValue, forKey: timeKey) }
    }

    static var order: Order {
        get {
            if let stored = defaults.object(forKey: dateKey) as? Int { return Order(rawValue: stored) ?? .yearFirst }
            return switch DateFormatter.dateFormat(fromTemplate: "yMd", options: 0, locale: .current)?.first {
            case "M": .monthFirst
            case "d": .dayFirst
            default: .yearFirst
            }
        }
        set { defaults.set(newValue.rawValue, forKey: dateKey) }
    }

    static var usesDeviceTime: Bool {
        get { defaults.object(forKey: deviceKey) as? Bool ?? true }
        set { defaults.set(newValue, forKey: deviceKey) }
    }

#if targetEnvironment(simulator)
    /// The time in a picture drawn for comparing.
    static var drawn: Date?
#else
    private static let drawn: Date? = nil
#endif

    static var now: Date {
        drawn ?? editing ?? Date().addingTimeInterval(usesDeviceTime ? 0 : defaults.double(forKey: offsetKey))
    }

    static func set(_ date: Date) {
        defaults.set(date.timeIntervalSinceNow, forKey: offsetKey)
        usesDeviceTime = false
    }

    /// Clock Adjustment's fields in the order Date Notation writes them, then the hour and the minute.
    static var fields: [Field] {
        switch order {
        case .yearFirst: [.year, .month, .day, .hour, .minute]
        case .monthFirst: [.month, .day, .year, .hour, .minute]
        case .dayFirst: [.day, .month, .year, .hour, .minute]
        }
    }

    private static let calendar = Calendar(identifier: .gregorian)

    private static func parts(_ date: Date) -> DateComponents {
        calendar.dateComponents([.year, .month, .day, .hour, .minute, .second], from: date)
    }

    /// `date` with a field stepped round within its range, as the console's are: the year from 2000 to
    /// 2099, and a day past the month's end brought back to it.
    static func step(_ date: Date, _ field: Field, by delta: Int) -> Date {
        func wrap(_ value: Int?, _ low: Int, _ high: Int) -> Int {
            let count = high - low + 1
            return low + (((value ?? low) + delta - low) % count + count) % count
        }
        func days(_ c: DateComponents) -> Int {
            calendar.date(from: DateComponents(year: c.year, month: c.month, day: 1))
                .flatMap { calendar.range(of: .day, in: .month, for: $0)?.count } ?? 28
        }
        var c = parts(date)
        switch field {
        case .year: c.year = wrap(c.year, 2000, 2099)
        case .month: c.month = wrap(c.month, 1, 12)
        case .day: c.day = wrap(c.day, 1, days(c))
        case .hour: c.hour = wrap(c.hour, 0, 23)
        case .minute: c.minute = wrap(c.minute, 0, 59)
        }
        c.day = min(c.day ?? 1, days(c))
        return calendar.date(from: c) ?? date
    }

    /// The date and time as Clock Adjustment shows them, each field on its own so the one being set
    /// can stand out.
    static func pieces(_ date: Date) -> [(text: String, field: Field?)] {
        let c = parts(date), hour = c.hour ?? 0
        func two(_ value: Int?) -> String { String(format: "%02d", value ?? 0) }
        var out: [(String, Field?)] = []
        for (index, field) in fields.prefix(3).enumerated() {
            if index > 0 { out.append(("/", nil)) }
            out.append((field == .year ? "\(c.year ?? 0)" : two(field == .month ? c.month : c.day), field))
        }
        out += [("  ", nil), ("\(is24Hour ? hour : (hour + 11) % 12 + 1)", .hour), (":", nil), (two(c.minute), .minute)]
        out.append((":00" + (is24Hour ? "" : hour < 12 ? " AM" : " PM"), nil))
        return out
    }

    /// "2026/11/28" in the order chosen.
    static func date(_ date: Date) -> String {
        pieces(date).prefix(5).map(\.text).joined()
    }

    /// "20:08:42" or "8:08:42 PM".
    static func time(_ date: Date) -> String {
        let c = parts(date), hour = c.hour ?? 0
        let rest = String(format: ":%02d:%02d", c.minute ?? 0, c.second ?? 0)
        return is24Hour ? "\(hour)\(rest)" : "\((hour + 11) % 12 + 1)\(rest) \(hour < 12 ? "AM" : "PM")"
    }

    /// When a save was written, as the BIOS writes it whatever the notation.
    static func stamp(_ date: Date) -> String {
        let c = parts(date)
        return String(format: "%04d/%02d/%02d  %2d:%02d:%02d",
                      c.year ?? 0, c.month ?? 0, c.day ?? 0, c.hour ?? 0, c.minute ?? 0, c.second ?? 0)
    }
}
#endif
