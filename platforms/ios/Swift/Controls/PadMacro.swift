// PadMacro.swift — a sequence of buttons and stick moves, and how the game gets it
// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum PadInput {
    /// In `ARMSX2PadButton` order.
    static let buttonIDs = ["up", "down", "left", "right", "cross", "circle", "square", "triangle",
                            "l1", "r1", "l2", "r2", "start", "select", "l3", "r3"]
    /// X and Y of the left stick, then of the right one, a byte each.
    static let centredSticks: UInt32 = 0x7f7f_7f7f

    static func mask(_ buttons: [String]) -> UInt32 {
        buttons.compactMap(buttonIDs.firstIndex).reduce(0) { $0 | 1 << UInt32($1) }
    }
}

struct PadMacro: Codable, Equatable, Identifiable {
    /// Without input it is a pause.
    struct Step: Codable, Equatable, Identifiable {
        var id = UUID()
        var buttons: [String] = []
        var sticks = PadInput.centredSticks
        var ms = 100

        var isPause: Bool { buttons.isEmpty && sticks == PadInput.centredSticks }
    }

    static let maxSteps = 512
    static let maxMS = 120_000
    static let stepRange = 10...30_000
    static let nameLength = 40

    var id = UUID()
    var name = ""
    var steps: [Step] = []

    var ms: Int { steps.reduce(0) { $0 + $1.ms } }
    var isFull: Bool { steps.count >= Self.maxSteps || ms >= Self.maxMS }
    var isPlayable: Bool { !steps.allSatisfy(\.isPause) }

    func step(at time: Double) -> Step? {
        var end = 0
        return steps.first {
            end += $0.ms
            return time < Double(end)
        }
    }

    /// `looping` leaves a gap, so a last press is not held on into the first.
    func phases(looping: Bool = false) -> [ARMSX2PadMacroPhase] {
        let gap = looping && steps.last?.isPause == false ? [Step(ms: 50)] : []
        return (steps + gap).map {
            ARMSX2PadMacroPhase(buttons: PadInput.mask($0.buttons), sticks: $0.sticks, minMS: Double($0.ms), maxMS: Double($0.ms))
        }
    }

    /// Drops what a hand-made or damaged file can hold.
    static func cleaned(_ list: [PadMacro]) -> [PadMacro] {
        var seen = Set<UUID>()
        return list.compactMap { macro in
            guard seen.insert(macro.id).inserted else { return nil }
            var macro = macro
            var ids = Set<UUID>(), left = maxMS
            macro.name = String(macro.name.prefix(nameLength))
            macro.steps = macro.steps.prefix(maxSteps).compactMap { step in
                guard left >= stepRange.lowerBound, ids.insert(step.id).inserted else { return nil }
                var step = step
                step.buttons = PadInput.buttonIDs.filter(step.buttons.contains)
                step.ms = min(max(step.ms, stepRange.lowerBound), stepRange.upperBound, left)
                left -= step.ms
                return step
            }
            return macro.isPlayable ? macro : nil
        }
    }
}

extension PadMacro {
    /// A recording, without the waits before its first press and after its last. Rounds the running time, so a long take does not drift.
    init(name: String, recording: [ARMSX2PadMacroPhase]) {
        self.name = name
        var time = 0.0
        for phase in recording {
            let start = Int(time.rounded())
            time += phase.minMS
            var step = Step(sticks: phase.sticks, ms: Int(time.rounded()) - start)
            step.buttons = PadInput.buttonIDs.enumerated().filter { phase.buttons & 1 << UInt32($0.offset) != 0 }.map(\.element)
            steps.append(step)
        }
        if steps.last?.isPause == true { steps.removeLast() }
        if steps.first?.isPause == true { steps.removeFirst() }
    }
}
