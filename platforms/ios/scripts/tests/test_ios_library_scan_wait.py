"""A start waits for a cancelled library scan, however often the player taps."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import read, swift


DRIVER = """
enum ISOEntry { static func normalizedIdentifierKeys(for name: String) -> Set<String> { [] } }

let library = GameLibraryActivityState()
var loads: [String] = []
var disc: CheckedContinuation<Void, Never>?
@MainActor func start(_ name: String, reads: Bool = false) {
    library.startLoad {
        loads.append(name)
        if reads { await withCheckedContinuation { disc = $0 } }
    }
}
@MainActor func expect(_ ok: Bool, _ what: String) { if !ok { print(what) } }
@MainActor func settle() async { try? await Task.sleep(for: .milliseconds(50)) }

start("first", reads: true)
await settle()
let ending = library.cancelLoad()
expect(ending != nil && library.cancelLoad() == ending, "a second tap no longer waits")

start("second")
await settle()
expect(loads == ["first"], "two scans at once")
let queued = library.cancelLoad()
expect(queued != nil, "nothing to wait for behind the first scan")
start("third")
disc?.resume()
await queued?.value
await settle()
expect(loads == ["first", "third"], "the scan after a cancelled one: \\(loads)")
expect(!library.isLoading && library.cancelLoad() == nil, "a finished scan holds up the start")
"""


class LibraryScanWait(unittest.TestCase):
    def test_every_start_waits_for_the_ending_scan(self):
        text = read(swift("GameLibraryModel.swift"))
        start = text.index("@MainActor\nfinal class GameLibraryActivityState {")
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "activity.swift").write_text(
                "import Foundation\n" + text[start:text.index("@MainActor\n@Observable", start)], encoding="utf-8")
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", "-swift-version", "6", str(build / "activity.swift"),
                            str(build / "main.swift"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
