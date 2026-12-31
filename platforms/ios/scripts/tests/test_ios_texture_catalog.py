import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import swift


CATALOG = swift("TextureCatalog.swift")

DRIVER = """
import Foundation
let data = try! Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1]))
guard let packs = TextureCatalog.parse(data) else { print("rejected"); exit(0) }
let owned = Set(CommandLine.arguments.dropFirst(2))
let context = ProcessInfo.processInfo.environment["CONTEXT"]
for pack in packs {
    print(pack.id, pack.serials.joined(separator: ","), TextureCatalog.serial(for: pack, context: context, owned: owned), pack.fileName)
}
"""

LOGIC = """
import Foundation
let args = Array(CommandLine.arguments.dropFirst())
let packs = TextureCatalog.parse(try! Data(contentsOf: URL(fileURLWithPath: args[0]))) ?? []
let ids = { (list: [TextureCatalogPack]) in list.map(\\.id).joined(separator: ",") }
switch args[1] {
case "search": print(ids(packs.filter { TextureCatalog.matches($0, query: args[2]) }))
case "sort": print(ids(TextureCatalog.sorted(packs, by: args[2] == "serial" ? .serial : .game)))
case "context": print(ids(TextureCatalog.contextFirst(TextureCatalog.sorted(packs, by: .game), context: args[2])))
case "creators":
    print(TextureCatalog.creatorGroups(packs).map { "\\($0.key):\\(ids($0.packs))" }.joined(separator: " "))
    print(TextureCatalog.creatorCount(packs))
case "action":
    for marker in args.dropFirst(2) {
        print(TextureCatalog.installAction(packs[0], marker: marker == "-" ? nil : marker))
    }
case "strip": print(ids(TextureCatalog.stripOrder(packs, day: Int(args[2])!) { $0.serials.contains(args[3]) }))
case "shuffle": print(TextureCatalog.shuffleOrder(count: Int(args[2])!, seed: UInt64(args[3])!))
case "grid":
    let count = Int(args[2])!, columns = Int(args[3])!
    print((0..<count).map { i -> String in
        let n = TextureCatalog.gridNeighbours(of: i, count: count, columns: columns)
        return "\\(n.up.map(String.init) ?? "h")/\\(n.down)"
    }.joined(separator: " "))
    print(TextureCatalog.columns(width: 375 - 32), TextureCatalog.columns(width: 1024 - 32))
case "name": print(TextureCatalog.initials(args[2]), TextureCatalog.nameColour(args[2]) == TextureCatalog.nameColour(args[2]))
case "lead":
    let lead = packs[0].lead
    print([lead?.page, lead?.avatar, lead?.tip, lead?.socials].map { $0?.host ?? "-" }.joined(separator: " "))
case "links":
    for pack in packs { print([pack.source, pack.lead?.page, pack.lead?.socials].map { $0?.host ?? "-" }.joined(separator: " ")) }
case "size": print(TextureCatalog.sizeText(Int64(args[2])!))
default:
    let cache = URL(fileURLWithPath: args[3])
    let written = (try? cache.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate ?? Date()
    let now = written.addingTimeInterval(Double(args[4])! * 3600)
    let loaded = await TextureCatalog.load(sources: [URL(string: args[2])!], cacheFile: cache, now: now)
    print(loaded.map { "\\(ids($0.packs)) \\($0.stale)" } ?? "nil")
}
"""

SHA = "AB" * 32


def entry(**changes):
    base = {"id": "p1", "name": "Pack", "gameTitle": "Game", "serials": ["slus 21287", "SLES_525.41"],
            "authors": ["someone"], "sourceUrl": "https://example.org/p", "downloadUrl": "https://example.org/p.tar.zst",
            "sizeBytes": 1000, "sha256": SHA, "format": "tar+zstd", "archiveRevision": 1, "decompressedSizeBytes": 2000}
    base.update(changes)
    return {k: v for k, v in base.items() if v is not None}


class TextureCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.build.name)
        (cls.dir / "main.swift").write_text(DRIVER, encoding="utf-8")
        cls.exe = cls.dir / "driver"
        subprocess.run(["xcrun", "swiftc", str(CATALOG), str(cls.dir / "main.swift"), "-o", str(cls.exe)],
                       check=True, capture_output=True)
        logic = cls.dir / "logic"
        logic.mkdir()
        (logic / "main.swift").write_text(LOGIC, encoding="utf-8")
        cls.logic = cls.dir / "logic-driver"
        cls.app_store = cls.dir / "app-store-driver"
        for exe, flags in ((cls.logic, []), (cls.app_store, ["-D", "ARMSX2_APP_STORE"])):
            subprocess.run(["xcrun", "swiftc", *flags, str(CATALOG), str(logic / "main.swift"), "-o", str(exe)],
                           check=True, capture_output=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def run_driver(self, catalog, *owned, context=None):
        path = self.dir / "catalog.json"
        path.write_text(json.dumps(catalog), encoding="utf-8")
        env = dict(os.environ, **({"CONTEXT": context} if context else {}))
        out = subprocess.run([str(self.exe), str(path), *owned], check=True, capture_output=True, text=True, env=env)
        return out.stdout.strip().splitlines()

    def run_logic(self, entries, *args, exe=None):
        path = self.dir / "logic.json"
        path.write_text(json.dumps({"schemaVersion": 2, "entries": entries}), encoding="utf-8")
        out = subprocess.run([str(exe or self.logic), str(path), *args], check=True, capture_output=True, text=True)
        return out.stdout.strip().splitlines()

    def library(self):
        return [
            entry(id="mh", name="Manhunt HD", gameTitle="Manhunt", serials=["SLUS-20827"],
                  creators=[{"name": "TexMaster", "avatar": "https://example.org/a.jpg", "page": "http://plain"}]),
            entry(id="pop", name="Sands", gameTitle="Prince of Persia: The Two Thrones", serials=["SLUS-21287"],
                  creators=[{"name": "akirus"}, {"name": "Helper"}]),
            entry(id="ape", name="Monkeys", gameTitle="Ape Escape 2", serials=["SLUS-20685"], creators=[]),
            entry(id="gta", name="Vice", gameTitle="GTA", serials=["SLES-50000"], authors=["Rockstar Fan"]),
        ]

    def test_search_reads_names_titles_serials_and_every_creator(self):
        lib = self.library()
        self.assertEqual(self.run_logic(lib, "search", "manhunt"), ["mh"])
        self.assertEqual(self.run_logic(lib, "search", "texmaster"), ["mh"])
        self.assertEqual(self.run_logic(lib, "search", "HELPER"), ["pop"])
        self.assertEqual(self.run_logic(lib, "search", " slus-21287 "), ["pop"])
        self.assertEqual(self.run_logic(lib, "search", ""), ["mh,pop,ape,gta"])

    def test_sorts_by_game_or_lowest_serial_and_puts_the_game_in_context_first(self):
        lib = self.library()
        self.assertEqual(self.run_logic(lib, "sort", "game"), ["ape,gta,mh,pop"])
        self.assertEqual(self.run_logic(lib, "sort", "serial"), ["gta,ape,mh,pop"])
        self.assertEqual(self.run_logic(lib, "context", "SLUS-21287"), ["pop,ape,gta,mh"])

    def test_creators_group_by_lead_with_the_unknown_last(self):
        groups, count = self.run_logic(self.library(), "creators")
        self.assertEqual(groups, "akirus:pop Rockstar Fan:gta TexMaster:mh :ape")
        self.assertEqual(count, "3")

    def test_only_https_creator_links_are_kept(self):
        creator = {"name": "A", "page": "http://x", "tip": "https://t", "socials": ["https://list"], "avatar": "ftp://a"}
        self.assertEqual(self.run_logic([entry(creators=[creator])], "lead"), ["- - t -"])
        lines = self.run_logic([entry(creators=[{"name": " ", "page": "https://x"}])], "creators")
        self.assertEqual(lines, [":p1", "0"])

    def test_the_app_store_build_keeps_the_pack_but_no_link_to_a_payment_site(self):
        hosts = ["www.patreon.com", "ko-fi.com", "WWW.PayPal.com", "paypal.me", "cash.app", "gbatemp.net", "notpatreon.com"]
        packs = [entry(id=f"p{i}", sourceUrl=f"https://{host}/x",
                       creators=[{"name": "A", "page": f"https://{host}/x", "socials": f"https://{host}/x"}])
                 for i, host in enumerate(hosts)]
        self.assertEqual(self.run_logic(packs, "links"), [" ".join([host] * 3) for host in hosts])
        self.assertEqual(self.run_logic(packs, "links", exe=self.app_store),
                         ["- - -"] * 5 + ["gbatemp.net " * 2 + "gbatemp.net", "notpatreon.com " * 2 + "notpatreon.com"])

    def test_install_action_follows_revision_then_sha(self):
        sha = SHA.lower()
        lines = self.run_logic([entry(archiveRevision=1)], "action", "-", "p1", f"p1 0 {sha}", f"p1 2 {sha}",
                               f"p1 1 {SHA}", f"p1 1 {'cd' * 32}")
        self.assertEqual(lines, ["download", "installed", "update", "installed", "installed", "update"])

    def test_strip_puts_the_players_games_first_and_one_cover_per_game(self):
        lib = self.library() + [entry(id="mh2", name="Other", gameTitle="manhunt", serials=["SLUS-20827"])]
        first = self.run_logic(lib, "strip", "20000", "SLUS-20827")[0].split(",")
        self.assertEqual(first[0], "mh")
        self.assertEqual(len(first), 4)
        self.assertEqual(self.run_logic(lib, "strip", "20000", "none"), self.run_logic(lib, "strip", "20000", "none"))

    def test_shuffle_is_a_permutation_that_the_seed_repeats(self):
        a = self.run_logic(self.library(), "shuffle", "50", "7")[0]
        self.assertEqual(a, self.run_logic(self.library(), "shuffle", "50", "7")[0])
        self.assertNotEqual(a, self.run_logic(self.library(), "shuffle", "50", "8")[0])
        self.assertEqual(sorted(json.loads(a)), list(range(50)))

    def test_grid_moves_down_a_column_and_up_to_the_header(self):
        cells, columns = self.run_logic(self.library(), "grid", "7", "3")
        self.assertEqual(cells, "h/3 h/4 h/5 0/6 1/6 2/6 3/6")
        self.assertEqual(columns, "2 6")

    def test_initials_and_sizes(self):
        self.assertEqual(self.run_logic(self.library(), "name", "Panda_Venom"), ["PV true"])
        self.assertEqual(self.run_logic(self.library(), "name", "Bl4ckH4nd"), ["BH true"])
        self.assertEqual(self.run_logic(self.library(), "name", "mvp899"), ["M true"])
        self.assertEqual(self.run_logic(self.library(), "size", str(241 << 20)), ["241 MB"])
        self.assertEqual(self.run_logic(self.library(), "size", str(int(1.2 * (1 << 30)))), ["1.2 GB"])

    def test_a_failed_source_falls_back_to_a_stale_cache(self):
        cache = self.dir / "cache.json"
        cache.write_text(json.dumps({"schemaVersion": 2, "entries": [entry(id="cached")]}), encoding="utf-8")
        bad = (self.dir / "missing.json").as_uri()
        self.assertEqual(self.run_logic([], "load", bad, str(cache), "7"), ["cached true"])
        self.assertEqual(self.run_logic([], "load", bad, str(cache), "1"), ["cached false"])
        good = self.dir / "good.json"
        good.write_text(json.dumps({"schemaVersion": 2, "entries": [entry(id="fresh")]}), encoding="utf-8")
        self.assertEqual(self.run_logic([], "load", good.as_uri(), str(cache), "7"), ["fresh false"])
        self.assertIn("fresh", cache.read_text(encoding="utf-8"))
        cache.unlink()
        self.assertEqual(self.run_logic([], "load", bad, str(cache), "0"), ["nil"])

    def test_bad_entries_drop_themselves_and_good_ones_survive(self):
        catalog = {"schemaVersion": 2, "entries": [
            entry(),
            entry(id="plain-http", downloadUrl="http://example.org/p.tar.zst"),
            entry(id="short-hash", sha256="abc"),
            entry(id="no-size", decompressedSizeBytes=None),
            entry(id="zip-in-schema-2", format="zip"),
            entry(id="split", parts=[{"downloadUrl": "https://example.org/1", "sizeBytes": 1, "sha256": SHA}]),
            entry(id="no-serial", serials=["not a serial"]),
            entry(id="wrong-type", sizeBytes="big"),
            entry(id="../escape"),
            entry(id="two\nlines"),
            entry(name="duplicate id"),
        ]}
        self.assertEqual(self.run_driver(catalog), ["p1 SLUS-21287,SLES-52541 SLUS-21287 p1.tar.zst"])

    def test_the_owned_region_is_installed_rather_than_the_first(self):
        catalog = {"schemaVersion": 2, "entries": [entry()]}
        self.assertEqual(self.run_driver(catalog, "SLES-52541")[0].split()[2], "SLES-52541")

    def test_the_game_in_context_beats_other_owned_regions(self):
        catalog = {"schemaVersion": 2, "entries": [entry()]}
        self.assertEqual(self.run_driver(catalog, "SLUS-21287", "SLES-52541", context="SLES-52541")[0].split()[2],
                         "SLES-52541")

    def test_schema_one_is_zip_only(self):
        catalog = {"schemaVersion": 1, "entries": [entry(format=None, decompressedSizeBytes=None, id="z"),
                                                   entry(id="tar")]}
        self.assertEqual([line.split()[0] for line in self.run_driver(catalog)], ["z"])

    def test_an_unknown_schema_or_nothing_usable_rejects_the_source(self):
        self.assertEqual(self.run_driver({"schemaVersion": 3, "entries": [entry()]}), ["rejected"])
        self.assertEqual(self.run_driver({"schemaVersion": 2, "entries": [entry(sha256="x")]}), ["rejected"])


if __name__ == "__main__":
    unittest.main()
