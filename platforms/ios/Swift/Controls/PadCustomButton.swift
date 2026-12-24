// PadCustomButton.swift — a pad button the player made, for rapid fire or macros
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// Part of the layout it was made in, so a game's own layout can have its own.
struct PadCustomButton: Codable, Equatable, Identifiable {
    enum Action: Codable, Equatable {
        case rapidFire(PadRapidFire)
        case macros(PadMacroTrigger)
    }

    static let idPrefix = "custom."
    static let limit = 12
    static let symbols = ["bolt.fill", "play.fill", "flame.fill", "scope", "target", "burst.fill", "star.fill",
                          "heart.fill", "shield.fill", "flag.fill", "figure.run", "hare.fill", "wand.and.stars", "repeat"]

    var id = Self.idPrefix + UUID().uuidString
    var name: String
    var symbol = Self.symbols[0]
    var action: Action

    /// Drops what a hand-made or damaged file can hold.
    static func cleaned(_ list: [PadCustomButton]) -> [PadCustomButton] {
        var seen = Set<String>()
        return list.filter { $0.id.hasPrefix(idPrefix) && seen.insert($0.id).inserted }.prefix(limit).compactMap {
            guard case .rapidFire(let fire) = $0.action else { return $0 }
            guard PadInput.mask(fire.buttons) != 0 else { return nil }
            var button = $0
            button.action = .rapidFire(fire.cleaned)
            return button
        }
    }
}

/// Presses its buttons again and again.
struct PadRapidFire: Codable, Equatable {
    enum Mode: String, Codable, CaseIterable {
        case hold, toggle, count
    }

    static let timeRange = 10...1000
    static let countRange = 1...30

    /// Pressed together.
    var buttons: [String] = []
    var mode = Mode.hold
    var count = 3
    var pressMS = 33
    var gapMS = 66
    /// Set for a random gap, from `gapMS` to this.
    var longestGapMS: Int?

    var phases: [ARMSX2PadMacroPhase] {
        [
            ARMSX2PadMacroPhase(buttons: PadInput.mask(buttons), sticks: PadInput.centredSticks, minMS: Double(pressMS), maxMS: Double(pressMS)),
            ARMSX2PadMacroPhase(buttons: 0, sticks: PadInput.centredSticks, minMS: Double(gapMS), maxMS: Double(longestGapMS ?? gapMS)),
        ]
    }

    var cleaned: PadRapidFire {
        func clamp(_ value: Int, _ range: ClosedRange<Int>) -> Int { min(max(value, range.lowerBound), range.upperBound) }
        var fire = self
        fire.count = clamp(count, Self.countRange)
        fire.pressMS = clamp(pressMS, Self.timeRange)
        fire.gapMS = clamp(gapMS, Self.timeRange)
        fire.longestGapMS = longestGapMS.map { clamp($0, fire.gapMS...Self.timeRange.upperBound) }
        return fire
    }
}

/// The macro each way of touching the button plays.
struct PadMacroTrigger: Codable, Equatable {
    var tap: UUID?
    var hold: UUID?
    var doubleTap: UUID?
    var doubleHold: UUID?
    var repeatsWhileHeld = true

    var macros: [UUID] { [tap, hold, doubleTap, doubleHold].compactMap(\.self) }
}

/// Tells the touches apart. It only waits where a longer or a second touch does something else.
@MainActor
final class PadMacroTouch {
    static let holdTime = Duration.milliseconds(250)
    static let secondTapTime = Duration.milliseconds(240)

    var trigger: PadMacroTrigger
    let play: (_ macro: UUID, _ held: Bool) -> Void
    let release: () -> Void
    private var isSecond = false
    private var isWaiting = false
    private var isHeld = false
    private var timer: Task<Void, Never>?

    init(_ trigger: PadMacroTrigger, play: @escaping (UUID, Bool) -> Void, release: @escaping () -> Void) {
        self.trigger = trigger
        self.play = play
        self.release = release
    }

    private var hasDouble: Bool { trigger.doubleTap != nil || trigger.doubleHold != nil }

    func changed(_ down: Bool) {
        timer?.cancel()
        let tap = isSecond ? trigger.doubleTap : trigger.tap, hold = isSecond ? trigger.doubleHold : trigger.hold
        let mayRepeat = hasDouble && !isSecond
        if down {
            if hold == nil, !mayRepeat {
                finish(tap)
            } else if tap == nil, !mayRepeat {
                finish(hold, held: true)
            } else {
                isWaiting = true
                after(Self.holdTime) { $0.finish(hold ?? tap, held: hold != nil) }
            }
        } else if isHeld {
            isHeld = false
            release()
        } else if isWaiting {
            isWaiting = false
            guard mayRepeat else { return finish(tap) }
            isSecond = true
            after(Self.secondTapTime) { $0.finish(tap) }
        }
    }

    private func finish(_ macro: UUID?, held: Bool = false) {
        isSecond = false
        isWaiting = false
        guard let macro else { return }
        isHeld = held
        play(macro, held)
    }

    private func after(_ time: Duration, _ run: @escaping (PadMacroTouch) -> Void) {
        timer = Task { [weak self] in
            try? await Task.sleep(for: time)
            if let self, !Task.isCancelled { run(self) }
        }
    }
}
