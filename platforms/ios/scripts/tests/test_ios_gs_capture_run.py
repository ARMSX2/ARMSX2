import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import swift


# A fake core: each poll reads the next status, and the clock moves only when the loop sleeps.
DRIVER = """
import Foundation

func report(_ ok: Bool, _ what: String) { if !ok { print(what) } }

@MainActor
func run(_ phases: [GSCapturePhase?], budget: Int = 1000, stopEarly: Bool = false, abandonAt: Int? = nil)
    async -> (last: GSCaptureStatus?, events: [String]) {
    var events: [String] = []
    var reads = 0
    var clock = Duration.zero
    let last = await GSCaptureRun.run(
        resume: { events.append("resume") },
        pause: { events.append("pause@\\(reads)") },
        status: {
            defer { reads += 1 }
            let phase = phases[min(reads, phases.count - 1)]
            return phase.map { GSCaptureStatus(phase: $0) }
        },
        stopEarly: { stopEarly },
        stop: { events.append("stop@\\(reads)") },
        discard: { events.append("discard@\\(reads)") },
        abandoned: { abandonAt.map { reads >= $0 } ?? false },
        budget: .milliseconds(budget),
        now: { clock },
        sleep: { clock += $0 })
    return (last, events)
}

// The game runs until the frames are in, stands still while the zip is packed, then the run ends.
var r = await run([.queued, .queued, .recording, .recording, .packing, .packing, .done])
report(r.last?.phase == .done, "normal: ended at \\(String(describing: r.last))")
report(r.events == ["resume", "pause@5"], "normal: \\(r.events)")

// No frame: the budget ends the run, pauses the game and drops the request.
r = await run([.queued], budget: 50)
report(r.last?.phase == .queued, "no frame: ended at \\(String(describing: r.last))")
report(r.events.count == 3 && r.events.first == "resume" && r.events[1].hasPrefix("pause") && r.events[2].hasPrefix("discard"),
       "no frame: \\(r.events)")

// Asked to stop early, the dump is stopped once, while recording.
r = await run([.queued, .recording, .recording, .recording, .packing, .done], stopEarly: true)
report(r.events.filter { $0.hasPrefix("stop") } == ["stop@2"], "stop early: \\(r.events)")
report(r.last?.phase == .done, "stop early: ended at \\(String(describing: r.last))")

// Leaving the app ends the run at once, and the game is paused again.
r = await run([.queued, .recording, .recording, .recording, .recording], abandonAt: 3)
report(r.events == ["resume", "pause@3", "discard@3"], "abandoned: \\(r.events)")

// A core that never answers gives nil, and the game is still paused again.
r = await run([nil], budget: 20)
report(r.last == nil && r.events == ["resume", "pause@5", "discard@5"], "no answer: \\(r.events)")

// A status read that fails mid-run keeps the last one it had.
r = await run([.queued, .recording, nil, .packing, nil, .done])
report(r.last?.phase == .done, "dropped read: ended at \\(String(describing: r.last))")
report(GSCaptureStatus(native: [3, 1, 2]) == GSCaptureStatus(phase: .packing, vsyncsToOpen: 1, vsyncsToRecorded: 2), "native status")
report(GSCaptureStatus(native: [9, 0, 0]) == nil && GSCaptureStatus(native: [1]) == nil, "native status: bad input")
"""


class GSCaptureRunTests(unittest.TestCase):
    def test_the_game_runs_only_as_long_as_the_capture_needs(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(swift("GSCaptureRun.swift")), str(build / "main.swift"),
                            "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
