// GSCaptureRun.swift — how long the game runs for a graphics capture
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// Mirrors the core's `GSDumpPhase`.
enum GSCapturePhase: Int, Sendable {
    case idle, queued, recording, packing, done
}

struct GSCaptureStatus: Equatable, Sendable {
    var phase: GSCapturePhase
    var vsyncsToOpen = 0
    var vsyncsToRecorded = 0

    /// The game has nothing more to give the dump: its frames are in, or it will not be made.
    var framesRecorded: Bool { phase == .packing || phase == .done || phase == .idle }
    /// Nothing more will happen to the zip.
    var closed: Bool { phase == .done || phase == .idle }

    init(phase: GSCapturePhase, vsyncsToOpen: Int = 0, vsyncsToRecorded: Int = 0) {
        (self.phase, self.vsyncsToOpen, self.vsyncsToRecorded) = (phase, vsyncsToOpen, vsyncsToRecorded)
    }

    init?(native: [NSNumber]) {
        guard native.count >= 3, let phase = GSCapturePhase(rawValue: native[0].intValue) else { return nil }
        self.init(phase: phase, vsyncsToOpen: native[1].intValue, vsyncsToRecorded: native[2].intValue)
    }
}

/// Runs the game until the dump's frames are in, then waits paused for the zip, all within `budget`.
enum GSCaptureRun {
    static let poll: Duration = .milliseconds(5)

    /// Returns the last status read, or nil if the core never answered.
    @MainActor
    static func run(resume: () -> Void, pause: () -> Void, status: () -> GSCaptureStatus?,
                    stopEarly: () -> Bool = { false }, stop: () -> Void = {}, discard: () -> Void = {},
                    abandoned: () -> Bool,
                    budget: Duration, now: () -> Duration, sleep: (Duration) async -> Void) async -> GSCaptureStatus? {
        let deadline = now() + budget
        var last = status()
        var stopped = false
        resume()
        while last?.framesRecorded != true, now() < deadline, !abandoned() {
            await sleep(poll)
            last = status() ?? last
            if !stopped, last?.phase == .recording, stopEarly() {
                stopped = true
                stop()
            }
        }
        pause()
        while last?.closed != true, now() < deadline, !abandoned() {
            await sleep(poll)
            last = status() ?? last
        }
        // A request still queued or open would block the next capture.
        if last?.closed != true { discard() }
        return last
    }
}
