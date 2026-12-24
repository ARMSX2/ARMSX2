"""An import never costs the player a file: the old one stays until the new one is complete."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import swift


DRIVER = """
import Foundation

#if os(Linux)
extension URL { static var documentsDirectory: URL { root.appendingPathComponent("Documents") } }
#endif
let root = URL(fileURLWithPath: CommandLine.arguments[1])
let library = root.appendingPathComponent("iso/Game.iso")
let staging = root.appendingPathComponent("tmp/Import")

func expect(_ url: URL, _ want: String?, _ what: String) {
    let got = try? String(contentsOf: url, encoding: .utf8)
    if got != want { print(what, got ?? "gone") }
}
func put(_ path: String, _ text: String) -> URL {
    let url = root.appendingPathComponent(path)
    try! FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
    try! text.write(to: url, atomically: false, encoding: .utf8)
    return url
}

_ = put("iso/Game.iso", "old")
let leftover = put("tmp/Import/leftover", "half a game")

// Files hands over the library's own file, here through a link as with /var and /private/var.
try! FileManager.default.createSymbolicLink(at: root.appendingPathComponent("link"), withDestinationURL: root)
try! ImportFileCopier.copy(from: root.appendingPathComponent("link/iso/Game.iso"), to: library)
expect(library, "old", "opened from the library")

if (try? ImportFileCopier.copy(from: root.appendingPathComponent("gone.iso"), to: library)) != nil { print("no error") }
expect(library, "old", "failed copy")
expect(leftover, nil, "an earlier launch's leftover")

let usb = put("usb/Game.iso", "new")
try! ImportFileCopier.copy(from: usb, to: library)
expect(library, "new", "replaced")
expect(usb, "new", "the source")

let picked = put("tmp/app-Inbox/Game.iso", "picked")
try! ImportFileCopier.copy(from: picked, to: library)
expect(library, "picked", "picked file")
expect(picked, nil, "the picker's copy")

let left = try! FileManager.default.contentsOfDirectory(atPath: staging.path)
if !left.isEmpty { print("left behind", left) }
"""


class ImportCopierTests(unittest.TestCase):
    def test_no_copy_costs_a_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            (build / "root/tmp").mkdir(parents=True)
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(swift("ImportFileCopier.swift")), str(build / "main.swift"),
                            "-o", str(exe)], check=True)
            out = subprocess.run([str(exe), str(build / "root")], check=True, capture_output=True, text=True,
                                 env={**os.environ, "TMPDIR": str(build / "root/tmp")})
            self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
