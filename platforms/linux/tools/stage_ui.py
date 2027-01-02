# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

"""Check the packaged executable after linking and stripping, then install the UI beside it."""

from pathlib import Path
import re
import shutil
import subprocess
import sys

SOURCE = Path(__file__).resolve().parents[3]


def check_exports(program):
    symbols = subprocess.check_output(["nm", "-D", "--defined-only", program], text=True)
    panel = set(re.findall(r"Java_com_armsx2_gamepanel_GamePanelNative_(\w+)", symbols))
    missing = {"games", "read", "load", "draws"} - panel
    if missing:
        raise ValueError(f"{program} lacks game panel exports: {sorted(missing)}")
    for root, cls, minimum in [
        ("platforms/android/app", "kr/co/iefriends/pcsx2/NativeApp", 200),
        ("platforms/linux", "com/armsx2/linux/HostBridge", 15),
    ]:
        with (SOURCE / root / "src/main/java" / (cls + ".java")).open() as source:
            names = set(re.findall(r"^\s*(?:\w+\s+)*native\s+[\w.\[\]]+\s+(\w+)\s*\(", source.read(), re.M))
        if len(names) < minimum:
            raise ValueError("only found %d natives in %s" % (len(names), cls))
        have = set(re.findall(r"Java_" + cls.replace("/", "_") + r"_(\w+)", symbols))
        if names - have:
            raise ValueError(f"{program} lacks {cls} exports: {sorted(names - have)}")


def stage(ui, program):
    check_exports(program)
    for name in ("libui.so", "native/libskiko-linux-arm64.so", "fonts/Roboto-Regular.ttf",
                 "notices/graalvm/LICENSE_NATIVEIMAGE.txt", "notices/Skia-LICENSE.txt", "notices/libraries.txt"):
        if not (ui / name).is_file() or not (ui / name).stat().st_size:
            raise ValueError(f"Missing or empty {ui / name}")
    symbols = subprocess.check_output(["nm", "-D", "--defined-only", ui / "libui.so"], text=True)
    if "JNI_CreateJavaVM" not in symbols.split():
        raise ValueError(f"{ui}/libui.so has no JNI entry point")
    for name in ("assets", "res", "fonts"):
        if not any((ui / name).iterdir()):
            raise ValueError(f"Empty {ui / name}")
    dest = program.parent / "ui"
    dest.mkdir()
    for name in ("assets", "res", "fonts", "native", "notices"):
        shutil.copytree(ui / name, dest / name)
    for library in ui.glob("*.so"):
        shutil.copy2(library, dest)


if __name__ == "__main__":
    stage(*map(Path, sys.argv[1:]))
