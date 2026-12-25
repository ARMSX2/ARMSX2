# test_ios_ps2_mode_downloads.py — what PS2 Mode takes from the icon server and GitHub, and what its Delete leaves
# SPDX-License-Identifier: GPL-3.0+

import importlib.util
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

from ios_source import ROOT, SWIFT, block, read

PS2 = SWIFT / "PS2Mode"

CHECKS = r"""
import CryptoKit
import Foundation

enum PS2Bios {
    static func u8(_ d: [UInt8], _ o: Int) -> Int { o < d.count ? Int(d[o]) : 0 }
    static func u16(_ d: [UInt8], _ o: Int) -> Int { u8(d, o) | u8(d, o + 1) << 8 }
    static func u32(_ d: [UInt8], _ o: Int) -> Int { u16(d, o) | u16(d, o + 2) << 16 }
}

%(shapes)s
%(digest)s

enum Icons {
    typealias OnProgress = @Sendable (Int, Int, Bool) async -> Void
    static let mostText = 16 << 20
    nonisolated(unsafe) static var kept: [String: Data] = [:]
    static func keep(_ packed: Data, _ hash: String) async -> Bool {
        kept[hash] = packed
        return true
    }
    %(unpack)s
}

enum News {
    enum Block: Equatable { case text(String), picture(URL) }
    %(blocks)s
    %(plain)s
}

enum Media {
    case music, videos
    struct File { let url: URL }
    static let coverTypes: Set = ["jpg", "jpeg", "png", "webp", "bmp"]
    var directory: URL { URL(fileURLWithPath: CommandLine.arguments[1]).appendingPathComponent(self == .music ? "music" : "videos") }
    %(delete)s
}

func make(_ path: String) -> URL {
    let url = URL(fileURLWithPath: CommandLine.arguments[1]).appendingPathComponent(path)
    try! FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
    try! Data("x".utf8).write(to: url)
    return url
}
func isThere(_ url: URL) -> Bool { FileManager.default.fileExists(atPath: url.path) }

@main
struct Checks {
    static func main() async throws {
        let folder = URL(fileURLWithPath: CommandLine.arguments[1])

        // A video goes alone: the pictures beside it are the player's own.
        let clip = make("videos/Trip/clip.mov"), photo = make("videos/Trip/photo.jpg"), lone = make("videos/Lone/a.mp4")
        precondition(Media.videos.delete([Media.File(url: clip)]) && !isThere(clip) && isThere(photo))
        precondition(Media.videos.delete([Media.File(url: lone)]) && !isThere(lone.deletingLastPathComponent()))
        // An album takes its cover with it, once its last song goes; nothing outside the folder goes.
        let songs = [make("music/Album/1.mp3"), make("music/Album/2.mp3")], cover = make("music/Album/cover.jpg"), out = make("else/3.mp3")
        precondition(Media.music.delete([Media.File(url: songs[0])]) && isThere(cover))
        precondition(Media.music.delete([Media.File(url: songs[1])]) && !isThere(cover.deletingLastPathComponent()) && isThere(Media.music.directory))
        precondition(!Media.music.delete([Media.File(url: out)]) && isThere(out))

        // The zip of every icon: names it doesn't know are passed over, a cut one gives what came whole.
        for (name, icons) in [("all.zip", ["0123456789abcdef", "fedcba9876543210"]), ("cut.zip", ["0123456789abcdef"]), ("packed.zip", [])] {
            Icons.kept = [:]
            let bytes = try await URLSession.shared.bytes(from: folder.appendingPathComponent(name)).0
            let count = try await Icons.unpack(bytes, total: 0) { _, _, _ in }
            precondition(count == icons.count && Set(Icons.kept.keys) == Set(icons), name)
        }
        precondition(Icons.kept.isEmpty)

        // Shapes as build_shapes.py hashes them, and whose they are.
        let icon = [UInt8](try Data(contentsOf: folder.appendingPathComponent("icon.bin"))), shape = CommandLine.arguments[2]
        let list = PS2IconShapes("# list\nSLUS-1,SLES-2 \(shape)\nSLUS-3 0000000000000000\n- 1111111111111111\n")
        precondition(list.judge(icon, for: "sles-2") == .own && list.judge(icon, for: "SLUS-3") == .otherGame && list.judge(icon, for: "SLUS-9") == .unknown)
        precondition(list.judge(Array(icon.dropLast()), for: "SLES-2") == .unknown)
        precondition(PS2IconShapes("A \(shape)\nB \(shape)\nC 00").judge(icon, for: "C") == .unknown)

        let notes = "## New\r\n- **Fast** `code`\n<img width=\"9\" src=\"https://a.b/1.png\">\nmiddle\n![x](http://a.b/2.png)![y](https://a.b/3.png \"t\")"
        precondition(News.blocks(notes) == [.text("New\n• Fast code"), .picture(URL(string: "https://a.b/1.png")!), .text("middle"), .picture(URL(string: "https://a.b/3.png")!)])
        print("OK")
    }
}
"""


def body(text, opening):
    return opening + block(text, opening).split(opening, 1)[-1]


def stored(name, data, method=0):
    return struct.pack("<4s5H3I2H", b"PK\3\4", 10, 0, method, 0, 0, zlib.crc32(data), len(data), len(data), len(name), 0) + name.encode() + data


def icon():
    """Two shapes of three vertices, as build_shapes.py reads them."""
    head = struct.pack("<5I", 0x10000, 2, 0, 0, 3)
    return head + bytes((7 * i) % 251 for i in range(3 * (2 * 8 + 16)))


class PS2ModeDownloads(unittest.TestCase):
    def test_downloads_and_delete(self):
        icons, news, media = (read(PS2 / name) for name in ("PS2OnlineIcons.swift", "PS2News.swift", "PS2Media.swift"))
        spec = importlib.util.spec_from_file_location("build_shapes", ROOT / "platforms/android/tools/memcard-icons/build_shapes.py")
        shapes = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(shapes)
        source = CHECKS % {
            "shapes": body(icons, "struct PS2IconShapes: Sendable {").replace("private init", "init"),
            "digest": body(icons, "private extension Insecure.SHA1Digest {"),
            "unpack": body(icons, "private nonisolated static func unpack(").replace("private ", "", 1),
            "blocks": body(news, "nonisolated static func blocks(_ notes: String) -> [Block] {"),
            "plain": body(news, "private nonisolated static func plain(_ text: String) -> String {"),
            "delete": body(media, "func delete(_ files: [File]) -> Bool {").replace("Self.", "Media."),
        }
        good, other = "memcard-icons/icons/0123456789abcdef.zst", "memcard-icons/icons/fedcba9876543210.zst"
        whole = stored(good, b"one" * 50) + stored("memcard-icons/../../x.zst", b"no") + stored("memcard-icons/index.txt.zst", b"text")
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "all.zip").write_bytes(whole + stored(other, b"two") + b"PK\1\2" + bytes(60))
            (folder / "cut.zip").write_bytes(whole + stored(other, b"two" * 50)[:90])
            (folder / "packed.zip").write_bytes(stored(good, b"one", method=8))
            (folder / "icon.bin").write_bytes(icon())
            (folder / "Checks.swift").write_text(source, encoding="utf-8")
            ran = subprocess.run(["xcrun", "swiftc", "-parse-as-library", "-O", "-assert-config", "Debug", "-enable-bare-slash-regex",
                                  "-o", name + "/checks", name + "/Checks.swift"], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stderr)
            ran = subprocess.run([name + "/checks", name, shapes.shape(icon())], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])


if __name__ == "__main__":
    unittest.main()
