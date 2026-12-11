"""Importing over an existing file must leave one usable copy after success or failure."""

import pathlib
import shutil
import subprocess
import tempfile
import unittest


COPIER = pathlib.Path(__file__).resolve().parents[2] / "Swift/Library/ImportFileCopier.swift"


@unittest.skipUnless(shutil.which("xcrun"), "requires the macOS Swift toolchain")
class ImportReplacementTests(unittest.TestCase):
    def test_publish_and_rollback(self):
        with tempfile.TemporaryDirectory() as work:
            root = pathlib.Path(work)
            main = root / "main.swift"
            main.write_text("""
import Foundation

let root = URL(fileURLWithPath: CommandLine.arguments[1])
let dest = root.appendingPathComponent("game.iso")
let source = root.appendingPathComponent("new.iso")
let old = Data([1, 2, 3])
let new = Data([4, 5, 6])
try old.write(to: dest)
try new.write(to: source)

func expectFailure(_ operation: () throws -> Void) {
    do { try operation(); fatalError("expected the import to fail") } catch {}
}
expectFailure { try ImportFileCopier.copy(from: source, to: dest) }
expectFailure { try ImportFileCopier.copy(from: root.appendingPathComponent("missing"), to: dest, replacing: true) }
try ImportFileCopier.copy(from: dest, to: dest, replacing: true)
let before = try Data(contentsOf: dest)
precondition(before == old)
try ImportFileCopier.copy(from: source, to: dest, replacing: true)
let after = try Data(contentsOf: dest)
precondition(after == new)
let remaining = try FileManager.default.contentsOfDirectory(atPath: root.path)
precondition(!remaining.contains(where: { $0.hasSuffix(".tmp") }))
""")
            binary = root / "test"
            subprocess.run(["xcrun", "swiftc", str(COPIER), str(main), "-o", str(binary)], check=True)
            subprocess.run([str(binary), str(root)], check=True)
