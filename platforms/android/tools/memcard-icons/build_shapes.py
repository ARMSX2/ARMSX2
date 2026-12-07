#!/usr/bin/env python3
"""Write the icon shape list (app/src/main/assets/memcard/icon_shapes.txt) the app uses to tell a
game's own save icon from another game's left on its disc.

Some discs carry another game's save icon, often a studio's earlier game left in the files. The
disc search (DiscIcons.kt) keeps the biggest icon it finds, so without this list such a game's
cover is the other game's icon until it has a save. The online icon set knows which titles each
icon belongs to.

One line per title, its serials and then the shape of each of its icons:
    SERIAL,SERIAL,... SHAPE SHAPE ...
Titles the set files one icon under are one line. "-" stands in for the serials of a title the
index gives no serial. A SHAPE is the first 8 bytes of SHA-1, in hex, over the vertex count (u32)
and every vertex's shape-0 position (x, y, z, s16), little-endian as in the icon: IconShapes.kt
computes the same. Shape only, because the set's copy of an icon has exactly the game's
positions, but its texture went through PNG.

usage: build_shapes.py SET_DIR OUT_FILE
  SET_DIR holds index.txt, catalog.txt and icons/HASH.zst (publish_icons.py's memcard-icons/), or
  icons/HASH.bin (build_index.py's output). .zst needs the zstandard module.

The app only knows the titles in the list it was built with: run this after publish_icons.py
whenever the set changes, and commit the new list with it.
"""
import collections, hashlib, os, re, struct, sys

SYS_SIZE = 964  # icon.sys, ahead of the icon in each of the set's files


def shape(icon):
    """The shape of a PS2 icon (see above), or None when the bytes aren't one."""
    if len(icon) < 20 or struct.unpack_from("<I", icon, 0)[0] != 0x00010000:
        return None
    shapes = struct.unpack_from("<I", icon, 4)[0]
    count = struct.unpack_from("<I", icon, 16)[0]
    stride = shapes * 8 + 16
    if not 1 <= shapes <= 64 or not 3 <= count <= 60000 or 20 + count * stride > len(icon):
        return None
    h = hashlib.sha1(struct.pack("<I", count))
    for k in range(count):
        o = 20 + k * stride
        h.update(icon[o:o + 6])
    return h.hexdigest()[:16]


def read_icon(icons, h):
    p = os.path.join(icons, h + ".bin")
    if os.path.isfile(p):
        return open(p, "rb").read()[SYS_SIZE:]
    import zstandard
    with open(os.path.join(icons, h + ".zst"), "rb") as f:
        return zstandard.ZstdDecompressor().stream_reader(f).read()[SYS_SIZE:]


def main():
    src, out = sys.argv[1:3]
    icons = os.path.join(src, "icons")

    titles = collections.defaultdict(set)  # icon hash -> the titles the catalog files it under
    for line in open(os.path.join(src, "catalog.txt"), encoding="utf-8"):
        cols = line.rstrip("\n").split("\t")
        if len(cols) >= 2 and re.fullmatch(r"[0-9a-f]{16}", cols[0]) and cols[1]:
            titles[cols[0]].add(cols[1])

    # Titles that share an icon are one game here: union them.
    parent = {}

    def find(t):
        parent.setdefault(t, t)
        while parent[t] != t:
            parent[t] = parent[parent[t]]
            t = parent[t]
        return t

    for ts in titles.values():
        first, *rest = sorted(ts)
        for t in rest:
            parent[find(t)] = find(first)

    serials = collections.defaultdict(set)  # group -> serials
    for line in open(os.path.join(src, "index.txt"), encoding="utf-8"):
        parts = line.split()
        if len(parts) == 2 and not line.startswith("#") and parts[1] in titles:
            serials[find(next(iter(titles[parts[1]])))].add(parts[0].upper())

    shapes = collections.defaultdict(set)  # group -> shapes of its icons
    bad = 0
    for h, ts in titles.items():
        s = shape(read_icon(icons, h))
        if s is None:
            bad += 1
            continue
        shapes[find(next(iter(ts)))].add(s)

    lines = sorted("%s %s" % (",".join(sorted(serials[g])) or "-", " ".join(sorted(shapes[g]))) for g in shapes)
    owners = collections.Counter(s for g in shapes for s in shapes[g])
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "w", encoding="ascii", newline="\n") as f:
        f.write("# Built by tools/memcard-icons/build_shapes.py from the online icon set (PS2IODB: Issung and\n")
        f.write("# contributors). SERIALS SHAPES per title; see the script for what a shape is.\n")
        for line in lines:
            f.write(line + "\n")
    print("%d titles (%d with serials), %d serials, %d shapes, %d shared by more than one title, %d icons unreadable; %s %.0f KB" % (
        len(lines), sum(1 for g in shapes if serials[g]), sum(len(serials[g]) for g in shapes),
        len(owners), sum(1 for n in owners.values() if n > 1), bad, out, os.path.getsize(out) / 1e3))


if __name__ == "__main__":
    main()
