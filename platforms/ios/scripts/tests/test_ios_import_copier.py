"""An import never costs the player a file: the old one stays until the new one is complete."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import read, swift


DRIVER = """
import Foundation

#if os(Linux)
extension URL { static var documentsDirectory: URL { root.appendingPathComponent("Documents") } }
#endif
enum ChdConverter {
    nonisolated(unsafe) static var free: Int64?
    static func freeBytes(at folder: URL) -> Int64? { free }
}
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
_ = ImportFileCopier.takeUnfinished()
expect(leftover, nil, "left by an earlier launch")

// Files hands over the library's own file, here through a link as with /var and /private/var.
try! FileManager.default.createSymbolicLink(at: root.appendingPathComponent("link"), withDestinationURL: root)
try! ImportFileCopier.copy(from: root.appendingPathComponent("link/iso/Game.iso"), to: library)
expect(library, "old", "opened from the library")

if (try? ImportFileCopier.copy(from: root.appendingPathComponent("gone.iso"), to: library)) != nil { print("no error") }
expect(library, "old", "failed copy")
expect(leftover, nil, "an earlier launch's leftover")

let index = put("iso/Game.iso.pindex.tmp", "index of old")
let usb = put("usb/Game.iso", "new")
try! ImportFileCopier.copy(from: usb, to: library)
expect(library, "new", "replaced")
expect(index, nil, "the old game's index")
expect(usb, "new", "the source")

let picked = put("tmp/app-Inbox/Game.iso", "picked")
try! ImportFileCopier.copy(from: picked, to: library)
expect(library, "picked", "picked file")
expect(picked, nil, "the picker's copy")

let pack = put("tmp/app-Inbox/Pack.zip", "read")
ImportFileCopier.discardCopy(pack)
ImportFileCopier.discardCopy(usb)
expect(pack, nil, "a picker's copy that was only read")
expect(usb, "new", "a file opened in place")

// What the panel shows, and its Cancel.
let big = put("usb/Big.iso", "")
let bytes: Int64 = 256 << 20
try! FileHandle(forWritingTo: big).truncate(atOffset: UInt64(bytes))
let half = root.appendingPathComponent("half")
let whole = Progress(totalUnitCount: -1)
try! ImportFileCopier.stream(from: big, to: half, progress: whole)
let size = try! FileManager.default.attributesOfItem(atPath: half.path)[.size] as! Int
if whole.completedUnitCount != bytes || whole.totalUnitCount != bytes || Int64(size) != bytes { print("progress", whole, size) }

let stopped = Progress(totalUnitCount: -1)
Thread.detachNewThread {
    while stopped.completedUnitCount == 0 { usleep(100) }
    stopped.cancel()
}
do {
    try ImportFileCopier.stream(from: big, to: half, progress: stopped)
    print("not cancelled")
} catch is CancellationError {} catch { print("cancel", error) }
if stopped.completedUnitCount >= bytes { print("cancelled too late") }

ChdConverter.free = bytes - 100
do {
    try ImportFileCopier.stream(from: big, to: half, progress: Progress(totalUnitCount: -1))
    print("no space check")
} catch let error as ImportFileCopier.NoSpace {
    if error.missing != 100 { print("missing", error.missing) }
} catch { print("space", error) }

if let name = ImportFileCopier.takeUnfinished() { print("every copy ended, but unfinished:", name) }

let left = try! FileManager.default.contentsOfDirectory(atPath: staging.path)
if !left.isEmpty { print("left behind", left) }
"""


class ImportCopierTests(unittest.TestCase):
    def test_no_copy_costs_a_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            (build / "root/tmp").mkdir(parents=True)
            # macOS has a fixed temporary folder, and it holds this test's own files too.
            (build / "copier.swift").write_text(
                read(swift("ImportFileCopier.swift")).replace("FileManager.default.temporaryDirectory", "root.appendingPathComponent(\"tmp\")"),
                encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(build / "copier.swift"), str(build / "main.swift"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe), str(build / "root")], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
