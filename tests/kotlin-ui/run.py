#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+
"""Tests the C++ side of the Kotlin UI (ENABLE_KOTLIN_UI) without the Kotlin UI and without a display.

Runs `armsx2-sdl --headless` with a small Java UI from java/ that draws four coloured areas through Skia, tells it
what to do over a socket, and reads the finished frames back over PINE.

    run.py --binary build/bin/armsx2-sdl --jdk /path/to/jdk [--bios-dir DIR] [--game FILE] [test ...]

Use GraalVM JDK 25 with Native Image. The jars (skiko-awt, its Linux runtime, kotlin-stdlib, coroutines)
are looked for in the Gradle cache, or in --lib. Tests that need a running game are skipped without --bios-dir; they boot
the BIOS, or --game.
"""

import argparse
import glob
import json
import os
import platform
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import traceback
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.dirname(os.path.dirname(HERE))
PINE_SLOT = 28311
WIDTH, HEIGHT = 640, 360

RED, GREEN, BLUE = (255, 0, 0), (0, 255, 0), (0, 0, 255)


class Failure(Exception):
    pass


def check(what, got, want):
    if got != want:
        raise Failure("%s: got %r, expected %r" % (what, got, want))


def near(what, got, want, tolerance=2):
    if any(abs(a - b) > tolerance for a, b in zip(got, want)):
        raise Failure("%s: got %r, expected about %r" % (what, got, want))


def wait_for(what, condition, timeout=30.0):
    deadline = time.monotonic() + timeout
    while True:
        value = condition()
        if value:
            return value
        if time.monotonic() > deadline:
            raise Failure("timed out waiting for " + what)
        time.sleep(0.05)


class Image:
    """An 8-bit RGB or RGBA PNG without interlacing."""

    def __init__(self, path):
        data = open(path, "rb").read()
        pos, idat = 8, b""
        while pos < len(data):
            size, kind = struct.unpack(">I4s", data[pos:pos + 8])
            body = data[pos + 8:pos + 8 + size]
            if kind == b"IHDR":
                self.w, self.h, _, color = struct.unpack(">IIBB", body[:10])
                self.bpp = {2: 3, 6: 4}[color]
            elif kind == b"IDAT":
                idat += body
            pos += size + 12
        raw, stride, bpp = zlib.decompress(idat), self.w * self.bpp, self.bpp
        self.rows, before = [], bytearray(stride)
        for y in range(self.h):
            start = y * (stride + 1)
            method, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
            for x in range(stride):
                left = row[x - bpp] if x >= bpp else 0
                up = before[x]
                corner = before[x - bpp] if x >= bpp else 0
                if method == 1:
                    row[x] = (row[x] + left) & 255
                elif method == 2:
                    row[x] = (row[x] + up) & 255
                elif method == 3:
                    row[x] = (row[x] + (left + up) // 2) & 255
                elif method == 4:
                    p = left + up - corner
                    pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                    row[x] = (row[x] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
            self.rows.append(row)
            before = row

    def at(self, fx, fy):
        x, y = int(self.w * fx), int(self.h * fy)
        return tuple(self.rows[y][x * self.bpp:x * self.bpp + 3])


class Pine:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(120)
        self.sock.connect(path)

    def command(self, opcode, args=b""):
        self.sock.sendall(struct.pack("<IB", len(args) + 5, opcode) + args)
        data = b""
        while len(data) < 4 or len(data) < struct.unpack("<I", data[:4])[0]:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise Failure("PINE connection closed")
            data += chunk
        if data[4] != 0:
            raise Failure("PINE command 0x%02x failed" % opcode)
        return json.loads(data[9:].rstrip(b"\0"))


class Emulator:
    def __init__(self, setup, name, args=(), settings=(), env=None):
        self.dir = os.path.join(setup.work, name)
        self.data = os.path.join(self.dir, "config", "ARMSX2")
        runtime = tempfile.mkdtemp(prefix="r", dir=setup.work)  # short: a socket's path has 107 characters
        os.makedirs(os.path.join(self.data, "inis"))
        self.ini = os.path.join(self.data, "inis", "PCSX2.ini")
        sections = {
            "UI": {"SettingsVersion": "1", "SetupWizardIncomplete": "false"},
            "EmuCore": {"EnablePINE": "true", "PINESlot": str(PINE_SLOT)},
            "EmuCore/GS": {"Renderer": "14", "OsdMessagesPos": "0"},
            "SPU2/Output": {"Backend": "Null"},
        }
        if setup.bios_dir:
            sections["Folders"] = {"Bios": setup.bios_dir}
        for section, key, value in settings:
            sections.setdefault(section, {})[key] = value
        with open(self.ini, "w") as f:
            for section, keys in sections.items():
                f.write("[%s]\n%s\n" % (section, "".join("%s = %s\n" % kv for kv in keys.items())))
        self.log_path = os.path.join(self.dir, "emu.log")
        environment = dict(os.environ, XDG_CONFIG_HOME=os.path.join(self.dir, "config"), XDG_RUNTIME_DIR=runtime)
        environment.pop("WAYLAND_DISPLAY", None)
        if setup.icd:
            environment.update(VK_DRIVER_FILES=setup.icd, VK_ICD_FILENAMES=setup.icd)
        environment.update({k: v.replace("@UI@", setup.ui) for k, v in (env or {}).items()})
        self.pine_path = os.path.join(runtime, "pcsx2.sock.%d" % PINE_SLOT)
        self.runtime = runtime
        self.ui_path = os.path.join(runtime, "ui.sock")
        self.shots = 0
        self.pine = self.ui = None
        self.process = subprocess.Popen([setup.program, "--headless", "%dx%d" % (WIDTH, HEIGHT)] + list(args),
                                        env=environment, stdout=open(self.log_path, "w"), stderr=subprocess.STDOUT)

    def connect(self, path, make):
        def attempt():
            if self.process.poll() is not None:
                raise Failure("the program ended with status %d" % self.process.returncode)
            try:
                return make(path)
            except (FileNotFoundError, ConnectionRefusedError):
                return None
        return wait_for(path, attempt, 60)

    def connect_pine(self):
        self.pine = self.connect(self.pine_path, Pine)

    def connect_ui(self):
        def make(path):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(120)
            s.connect(path)
            return s.makefile("rw", encoding="utf-8", newline="\n")
        self.ui = self.connect(self.ui_path, make)

    def tell(self, *words):
        self.ui.write("\t".join(str(w) for w in words) + "\n")
        self.ui.flush()
        answer = self.ui.readline().rstrip("\n")
        if answer.startswith("error"):
            raise Failure("%s: %s" % (words, answer))
        return answer

    def events(self):
        return [e for e in self.tell("events").split("\x1f") if e]

    def wait_event(self, pattern, seen=None, timeout=30.0):
        seen = [] if seen is None else seen

        def look():
            seen.extend(self.events())
            return next((e for e in seen if re.search(pattern, e)), None)
        return wait_for("event %r" % pattern, look, timeout)

    def shot(self):
        self.shots += 1
        path = os.path.join(self.dir, "shot%d.png" % self.shots)
        raw = path.encode()
        reply = self.pine.command(0x16, struct.pack("<I", len(raw)) + raw + struct.pack("<I", 0))
        if not reply.get("ok"):
            raise Failure("screenshot: %s" % reply)
        return Image(path)

    def stats(self):
        return self.pine.command(0x10)

    def log(self):
        """The program's log, which starts on its output and goes on in a file."""
        paths = [self.log_path, os.path.join(self.data, "logs", "emulog.txt")]
        return "".join(open(p, errors="replace").read() for p in paths if os.path.exists(p))

    def read_ini(self):
        out, section = {}, None
        for line in open(self.ini):
            line = line.strip()
            if line.startswith("["):
                section = line[1:-1]
            elif "=" in line:
                key, value = (s.strip() for s in line.split("=", 1))
                out.setdefault((section, key), []).append(value)
        return out

    def boot(self, setup):
        self.tell("boot", setup.game)
        wait_for("the game", lambda: self.tell("active") == "true")
        wait_for("its first frames", lambda: int(self.tell("frames")) > 30, 120)

    def stop(self, sig=signal.SIGTERM):
        """Ends the program and checks that it ended by itself and well."""
        if self.process.poll() is None:
            self.process.send_signal(sig)
        try:
            status = self.process.wait(30)
        except subprocess.TimeoutExpired:
            self.kill()
            raise Failure("the program did not end")
        check("exit status", status, 0)
        # The loader can report invalid instance extensions before our debug messenger exists.
        for line in self.log().splitlines():
            if "Validation Error:" in line or "VUID-" in line:
                raise Failure(line)

    def kill(self):
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(20)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


class Setup:
    def __init__(self, args):
        self.work = tempfile.mkdtemp(prefix="kotlin-ui-", dir=args.work)
        self.bios_dir = os.path.abspath(args.bios_dir) if args.bios_dir else None
        self.game = os.path.abspath(args.game) if args.game else ""
        self.gt4_state = args.gt4_state
        icds = glob.glob("/usr/share/vulkan/icd.d/lvp_icd*%s*.json" % platform.machine())
        self.icd = args.icd or (icds[0] if icds else None)
        if self.icd == "none":
            self.icd = None

        # The program looks for ui/ beside itself, so it gets a directory of its own.
        app = os.path.join(self.work, "app")
        ui = os.path.join(app, "ui")
        os.makedirs(os.path.join(ui, "lib"))
        binary = os.path.realpath(args.binary)
        self.program = os.path.join(app, "armsx2-sdl")
        try:
            os.link(binary, self.program)
        except OSError:
            shutil.copy2(binary, self.program)
        os.symlink(os.path.join(os.path.dirname(binary), "resources"), os.path.join(app, "resources"))
        self.ui = ui
        os.mkdir(os.path.join(ui, "native"))

        jars = []
        for name in ("skiko-awt-[0-9]*.jar", "skiko-awt-runtime-linux-*.jar", "kotlin-stdlib-[0-9]*.jar",
                     "kotlinx-coroutines-core-jvm-[0-9]*.jar"):
            if args.lib:
                found = glob.glob(os.path.join(args.lib, name))
            else:
                found = glob.glob(os.path.expanduser("~/.gradle/caches/modules-2/files-2.1/*/*/*/*/" + name))
            found = [f for f in found if not f.endswith("-sources.jar")]
            if not found:
                raise SystemExit("run.py: no %s; build platforms/linux once, or pass --lib" % name)
            version = lambda f: [int(n) for n in re.findall(r"\d+", os.path.basename(f).split("-")[-1])]
            jars.append(max(found, key=version))
            os.symlink(jars[-1], os.path.join(ui, "lib", os.path.basename(jars[-1])))

        classes = os.path.join(self.work, "classes")
        sources = glob.glob(os.path.join(HERE, "java", "**", "*.java"), recursive=True)
        tool = lambda name: os.path.join(args.jdk, "bin", name)
        subprocess.check_call([tool("javac"), "-nowarn", "-d", classes, "-cp", ":".join(jars)] + sources)
        subprocess.check_call([tool("jar"), "cf", os.path.join(ui, "lib", "0-ui.jar"), "-C", classes, "."])
        subprocess.check_call([os.path.abspath(tool("jar")), "xf", os.path.abspath(jars[1]), "libskiko-linux-arm64.so"],
                              cwd=os.path.join(ui, "native"))
        config = os.path.join(self.work, "metadata")
        subprocess.check_call([sys.executable, os.path.join(SOURCE, "platforms/linux/tools/native_metadata.py"),
                               os.path.join(ui, "lib"), config])
        subprocess.check_call([tool("native-image"), "-J-Xmx5g", "--parallelism=4", "-Ob", "--shared",
                               "--enable-native-access=ALL-UNNAMED", "-Djava.awt.headless=true",
                               "-H:ConfigurationFileDirectories=" + config, "-cp", ":".join([classes] + jars),
                               "-o", os.path.join(ui, "image")])
        subprocess.check_call(["cc", "-shared", "-fPIC", "-o", os.path.join(ui, "testsdl.so"), os.path.join(HERE, "testsdl.c"),
                               "-I", os.path.join(args.jdk, "include"), "-I", os.path.join(args.jdk, "include", "linux")])

    def install_image(self, broken):
        path = os.path.join(self.ui, "libui.so")
        if os.path.islink(path):
            os.unlink(path)
        os.symlink("testsdl.so" if broken else "image.so", path)


# Tests --------------------------------------------------------------------------------------------------------


def check_picture(image, version=1, background=(0, 0, 0)):
    near("top left", image.at(0.25, 0.1), RED)
    near("top right", image.at(0.75, 0.1), GREEN)
    near("stripe", image.at(0.25, 0.28), (0, 0, version * 40 & 255))
    near("half transparent", image.at(0.25, 0.75), tuple(int(c * 127 / 255 + b * 128 / 255) for c, b in zip(background, BLUE)))
    near("transparent", image.at(0.75, 0.75), background)


def test_library(setup, emu):
    """The UI comes up without a game, is drawn on Vulkan, and only presents when it has something new."""
    emu.connect_pine()
    emu.connect_ui()
    seen = []
    emu.wait_event(r"^GS gpuDraw new %dx%d" % (WIDTH, HEIGHT), seen)
    check("run", [e for e in seen if " run " in e], ["main run %dx%d 30.0 library=true" % (WIDTH, HEIGHT)])
    check_picture(emu.shot())
    version = int(emu.tell("redraw"))
    check_picture(emu.shot(), version)

    time.sleep(1)
    before = int(emu.tell("presented"))
    time.sleep(1)
    check("presents with nothing new", int(emu.tell("presented")) - before, 0)
    emu.tell("redraw")
    wait_for("a present for the new picture", lambda: int(emu.tell("presented")) > before)
    emu.stop()


def test_resize(setup, emu):
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("sdl", "resize", 800, 400)
    seen = []
    emu.wait_event(r"gpuDraw new 800x400", seen)
    check("resize upcalls", [e for e in seen if e.startswith("GS")],
          ["GS gpuShutdown lost=false", "GS gpuInit", "GS onResize 800x400 30.0", "GS gpuDraw new 800x400"])
    image = emu.shot()
    check("size", (image.w, image.h), (800, 400))
    check_picture(image)
    emu.stop()


def test_input(setup, emu):
    """Controller, keyboard and text, and who gets them."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    check("default region", emu.tell("circle"), "false")
    check("attach", emu.tell("sdl", "attach"), "true")
    seen = []
    # There can be real ones.
    device = emu.wait_event("onDevice .* 'Test pad' .* nintendo=true true$", seen).split(" onDevice ")[1].split()[0]

    keys = {0: 96, 1: 97, 2: 99, 3: 100, 11: 19, 12: 20, 13: 21, 14: 22, 6: 108, 4: 109, 5: 110, 9: 102, 10: 103}
    for button, code in keys.items():
        emu.tell("sdl", "button", button, 1)
        emu.wait_event(r"onKey %s 0x401 %d down 0" % (device, code))
        emu.tell("sdl", "button", button, 0)
        emu.wait_event(r"onKey %s 0x401 %d up" % (device, code))

    emu.tell("sdl", "button", 12, 1)
    emu.wait_event("onKey %s 0x401 20 down repeat" % device)
    emu.tell("sdl", "button", 12, 0)
    emu.wait_event("onKey %s 0x401 20 up" % device)

    emu.tell("sdl", "axis", 1, 32767)
    emu.wait_event(r"onAxes %s 0.00 1.00 0.00 0.00" % device)
    emu.tell("visible", 0, 0)
    emu.wait_event(r"onAxes %s 0.00 0.00 0.00 0.00" % device)
    emu.events()
    emu.tell("sdl", "button", 0, 1)
    emu.tell("sdl", "button", 0, 0)
    emu.tell("sdl", "key", 40, 1)
    time.sleep(0.3)
    check("input while hidden", [e for e in emu.events() if "down" in e], [])

    # A button pressed in the menu and released after it closed.
    emu.tell("visible", 1, 1)
    emu.tell("sdl", "button", 0, 1)
    emu.wait_event("onKey %s 0x401 96 down" % device)
    emu.tell("visible", 0, 0)
    emu.tell("sdl", "button", 0, 0)
    emu.wait_event("onKey %s 0x401 96 up" % device)

    emu.tell("visible", 1, 1)
    emu.tell("sdl", "key", 40, 1)
    emu.wait_event("onKey 1 0x101 66 down")
    emu.tell("sdl", "text", "h\u00e9\U0001f3ae")
    emu.wait_event("onText h\u00e9\U0001f3ae$")

    # SDL_EVENT_MOUSE_MOTION, _BUTTON_DOWN, _BUTTON_UP, _WHEEL
    for event, upcall in ((0x400, "1 0 30 40 false 0 0.0"), (0x401, "0 0 30 40 false 0 0.0"),
                          (0x402, "2 0 30 40 false 0 0.0"), (0x403, "3 0 30 40 false 0 -1.0")):
        emu.tell("sdl", "mouse", event, 30, 40, -1)
        emu.wait_event("onPointer " + upcall)
    emu.stop()


def test_reconnect(setup, emu):
    """Unplug a tilted pad while the D-pad is repeating, then use its replacement."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")

    def attach():
        check("attach", emu.tell("sdl", "attach"), "true")
        return emu.wait_event("onDevice .* 'Test pad' .*nintendo=true true$").split(" onDevice ")[1].split()[0]

    device = attach()
    emu.tell("sdl", "axis", 1, 32767)
    emu.wait_event(f"onAxes {device} 0.00 1.00 ")
    emu.tell("sdl", "button", 12, 1)
    emu.wait_event(f"onKey {device} 0x401 20 down repeat")
    check("detach", emu.tell("sdl", "detach"), "true")
    seen = []
    emu.wait_event(f"onDevice {device} '' .* false$", seen)
    check("released once", sum(f"onKey {device} 0x401 20 up" in e for e in seen), 1)
    time.sleep(0.3)
    check("no further repeats", [e for e in emu.events() if f"onKey {device} " in e], [])
    replacement = attach()
    emu.tell("sdl", "axis", 0, 32767)
    emu.wait_event(f"onAxes {replacement} 1.00 0.00 ")
    emu.tell("sdl", "button", 12, 1)
    emu.wait_event(f"onKey {replacement} 0x401 20 down 0")
    emu.tell("sdl", "button", 12, 0)
    emu.wait_event(f"onKey {replacement} 0x401 20 up")
    emu.stop()


def test_settings(setup, emu):
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    before = emu.read_ini()
    emu.tell("set", "EmuCore/GS", "upscale_multiplier", "float", "2.5")
    emu.tell("set", "UI", "Test", "string", "h\u00e9\U0001f3ae")
    emu.tell("set", "GameList", "RecursivePaths", "list", "/a b\\n/c")
    emu.tell("commit")
    want = dict(before)
    want["EmuCore/GS", "upscale_multiplier"] = ["2.5"]
    want["UI", "Test"] = ["h\u00e9\U0001f3ae"]
    want["GameList", "RecursivePaths"] = ["/a b", "/c"]
    check("PCSX2.ini", emu.read_ini(), want)

    flat = emu.tell("settings").split("\x1f")
    triples = [tuple(flat[i:i + 3]) for i in range(0, len(flat), 3)]
    check("getBaseSettings", sorted(triples), sorted((s, k, v) for (s, k), values in want.items() for v in values))

    for section, key in (("UI", "Test"), ("GameList", "RecursivePaths")):
        emu.tell("set", section, key, "string")
        del want[section, key]
    # A live setter must not reach the file, not even with the next commit.
    emu.tell("upscale", "3")
    emu.tell("commit")
    check("PCSX2.ini after deleting", emu.read_ini(), want)
    emu.stop()


def test_window_hotkeys(setup, emu):
    """SDL has no window mode or mouse lock toggle. Keep bindings shared with Qt."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    options = emu.tell("inputOptions").split("\x1f")
    keys = {key for group, key in zip(options[::3], options[1::3]) if group == "Hotkeys"}
    check("pause remains available", "OpenPauseMenu" in keys, True)
    check("unsupported SDL actions", sorted(keys & {"ToggleFullscreen", "ToggleMouseLock"}), [])
    emu.tell("set", "Pad1", "AxisScale", "float", "1.33")
    emu.tell("commit")
    for section, key, binding in test_window_hotkeys.settings:
        check(key, emu.read_ini()[section, key], [binding])
    emu.stop()


test_window_hotkeys.settings = [("Hotkeys", "ToggleFullscreen", "Keyboard/F11"),
                                ("Hotkeys", "ToggleMouseLock", "Keyboard/F10")]


def test_input_profile(setup, emu):
    """Both wheel pedal bindings survive a profile round trip outside the default folder."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    pedals = ["SDL-0/+RightTrigger", "Keyboard/W"]
    emu.tell("set", "USB2", "Type", "string", "Pad")
    emu.tell("set", "USB2", "Pad_subtype", "int", "0")
    emu.tell("set", "USB2", "Pad_Throttle", "list", "\\n".join(pedals))
    emu.tell("commit")
    check("base pedals", emu.read_ini()["USB2", "Pad_Throttle"], pedals)
    check("save profile", emu.tell("saveProfile", "Race", "false"), "true")
    check("relocated profile", os.path.isfile(os.path.join(emu.data, "my profiles", "Race.ini")), True)
    check("list profiles", emu.tell("profiles"), "Race")
    check("protect existing profile", emu.tell("saveProfile", "Race", "false"), "false")
    emu.tell("set", "USB2", "Type", "string", "None")
    emu.tell("set", "USB2", "Pad_Throttle", "string", "Keyboard/X")
    emu.tell("set", "Hotkeys", "OpenPauseMenu", "string", "Keyboard/Escape")
    emu.tell("commit")
    check("load profile", emu.tell("loadProfile", "Race"), "true")
    restored = emu.read_ini()
    check("wheel", restored["USB2", "Type"], ["Pad"])
    check("restored pedals", restored.get(("USB2", "Pad_Throttle")), pedals)
    check("shared hotkeys", restored["Hotkeys", "OpenPauseMenu"], ["Keyboard/Escape"])
    emu.stop()


test_input_profile.settings = [("Folders", "InputProfiles", "my profiles")]


def test_exceptions(setup, emu):
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("throw")
    wait_for("the stack in the log", lambda: "IllegalStateException: asked to fail" in emu.log() and "HostBridge.gpuDraw" in emu.log())
    check_picture(emu.shot(), 2)
    emu.stop()


def test_draw_failure(setup, emu):
    """A failed GPU draw must replace the stale frame and keep accepting new pictures."""
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    check_picture(emu.shot())
    version = int(emu.tell("failDraw"))
    check_picture(emu.shot(), version)
    seen = []
    emu.wait_event("softwareDraw", seen, timeout=5)
    check("shutdown", [e for e in seen if "gpuShutdown" in e], ["GS gpuShutdown lost=false"])
    version = int(emu.tell("redraw"))
    check_picture(emu.shot(), version)
    emu.tell("set", "EmuCore/GS", "Renderer", "int", "12")
    emu.tell("commit")
    wait_for("the renderer change", lambda: "Reopening GS with new device" in emu.log())
    check_picture(emu.shot(), version)
    emu.tell("set", "EmuCore/GS", "Renderer", "int", "14")
    emu.tell("commit")
    emu.wait_event("gpuDraw new")
    check_picture(emu.shot(), version)
    emu.stop()


test_draw_failure.env = {"LIBGL_ALWAYS_SOFTWARE": "1"}


def test_osd_message(setup, emu):
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("visible", 1, 0)
    check_picture(emu.shot())
    emu.tell("osd", "State saved", 30)
    # The message fades in, and only the UI makes an idle program present.
    def shown():
        emu.tell("redraw")
        return emu.shot().at(0.03, 0.06)[0] < 100
    wait_for("the message over the UI", shown)
    emu.stop()


test_osd_message.settings = [("EmuCore/GS", "OsdMessagesPos", "1")]


def test_exit_app(setup, emu):
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("exit")
    emu.stop(0)


def test_opengl(setup, emu):
    """A renderer without Vulkan gets the picture from memory."""
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("softwareDraw %dx%d" % (WIDTH, HEIGHT))
    check_picture(emu.shot())
    version = int(emu.tell("redraw"))
    wait_for("the new picture", lambda: emu.shot().at(0.25, 0.28)[2] == version * 40)
    check_picture(emu.shot(), version)
    emu.stop()


test_opengl.settings = [("EmuCore/GS", "Renderer", "12")]
test_opengl.env = {"LIBGL_ALWAYS_SOFTWARE": "1"}


def test_renderer_switch(setup, emu):
    """Vulkan to OpenGL and back destroys the device each time."""
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("set", "EmuCore/GS", "Renderer", "int", "12")
    emu.tell("commit")
    seen = []
    emu.wait_event("softwareDraw", seen)
    check("shutdown", [e for e in seen if "gpuShutdown" in e], ["GS gpuShutdown lost=false"])
    check_picture(emu.shot())
    version = int(emu.tell("redraw"))
    emu.tell("set", "EmuCore/GS", "Renderer", "int", "14")
    emu.tell("commit")
    emu.wait_event("gpuDraw new")
    check_picture(emu.shot(), version)
    emu.stop()


test_renderer_switch.env = {"LIBGL_ALWAYS_SOFTWARE": "1"}


def test_game(setup, emu):
    """From the library into a game, its menu, a save, and back."""
    emu.connect_pine()
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.boot(setup)
    ini = emu.read_ini()

    # Hidden: no calls and no drawing, while the game goes on presenting.
    emu.tell("visible", 0, 0)
    time.sleep(0.5)
    first, frames = emu.stats(), int(emu.tell("frames"))
    wait_for("60 more frames", lambda: int(emu.tell("frames")) > frames + 60, 60)
    last = emu.stats()
    check("overlay hidden", last["overlay_visible"], False)
    for counter in ("overlay_frames", "overlay_client_calls"):
        check(counter + " while hidden", last[counter] - first[counter], 0)

    # A translucent menu over the paused game.
    emu.events()
    points = [(x, y) for x in (0.05, 0.1, 0.2, 0.3, 0.4, 0.45) for y in (0.55, 0.6, 0.7, 0.8, 0.9)]
    for _ in range(40):
        emu.tell("pause")
        emu.wait_event("vmSetPaused true")
        game = emu.shot()
        lit = sum(max(game.at(x, y)) > 40 for x, y in points)
        if lit >= 3:
            break
        emu.tell("resume")
        emu.wait_event("vmSetPaused false")
        time.sleep(0.3)
    else:
        raise Failure("the game never drew anything bright under the menu")
    emu.tell("visible", 1, 0)
    version = int(emu.tell("redraw"))
    menu = emu.shot()
    print("    blended over %d bright points" % lit)
    near("top left", menu.at(0.25, 0.1), RED)
    near("stripe", menu.at(0.25, 0.28), (0, 0, version * 40 & 255))
    for x, y in points:
        under = game.at(x, y)
        near("blend at %.2f, %.2f" % (x, y), menu.at(x, y), tuple(c * 127 / 255 + b * 128 / 255 for c, b in zip(under, BLUE)), 3)
        check("untouched at %.2f, %.2f" % (x + 0.5, y), menu.at(x + 0.5, y), game.at(x + 0.5, y))

    # The renderer pill: the device stays.
    for renderer in ("software", "vulkan"):
        emu.events()
        emu.tell("renderer", renderer)
        version = int(emu.tell("redraw"))
        time.sleep(1)
        image = emu.shot()
        near("top left on " + renderer, image.at(0.25, 0.1), RED)
        near("stripe on " + renderer, image.at(0.25, 0.28), (0, 0, version * 40 & 255))
        check("device kept", [e for e in emu.events() if "gpuShutdown" in e], [])

    emu.tell("resume")
    emu.tell("visible", 0, 0)
    emu.wait_event("vmSetPaused false")
    frames = int(emu.tell("frames"))
    wait_for("the game to go on", lambda: int(emu.tell("frames")) > frames + 10)
    check("PCSX2.ini", emu.read_ini(), ini)

    emu.tell("shutdown")
    wait_for("runVMThread to return", lambda: emu.tell("bootResult") != "running")
    check("runVMThread", emu.tell("bootResult"), "true 0 ")
    emu.tell("visible", 1, 1)
    version = int(emu.tell("redraw"))
    check_picture(emu.shot(), version)

    emu.boot(setup)
    emu.stop()


test_game.needs_bios = True


def test_pointer_game(setup, emu):
    """Use a release hotkey to observe mouse routing and focus loss in a running VM."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.boot(setup)
    emu.tell("visible", 0, 0)
    emu.events()

    def mouse(event, delta=0):
        # Keep the absolute position fixed so only relative motion can trigger X+.
        emu.tell("sdl", "mouse", event, 0, 0, delta)

    motion, down, up, wheel = range(0x400, 0x404)
    mouse(motion, 100)
    emu.wait_event("vmSetPaused true", timeout=5)
    mouse(wheel, -1)
    emu.wait_event("vmSetPaused false", timeout=5)
    mouse(down)
    emu.tell("sdl", "focus", 0)
    emu.wait_event("vmSetPaused true", timeout=5)
    emu.tell("sdl", "focus", 1)
    mouse(up)

    emu.tell("visible", 1, 0)
    mouse(motion, 100)
    mouse(wheel, -1)
    mouse(down)
    emu.tell("sdl", "key", 40, 1)  # Enter
    emu.tell("sdl", "focus", 0)
    seen = []
    emu.wait_event("onPointer 4 ", seen, timeout=5)
    emu.wait_event("onKey 1 0x101 66 up", seen, timeout=5)
    check("menu wheel", sum("onPointer 3 0 0 0 false 0 -1.0" in e for e in seen), 1)
    emu.tell("sdl", "focus", 1)
    emu.tell("visible", 0, 0)
    mouse(up)
    emu.tell("sdl", "key", 40, 0)
    time.sleep(0.3)
    seen.extend(emu.events())
    check("late releases and menu events", [e for e in seen if "vmSetPaused" in e], [])
    check("menu key releases", sum("onKey 1 0x101 66 up" in e for e in seen), 1)
    mouse(wheel, -1)
    emu.wait_event("vmSetPaused false", timeout=5)
    emu.tell("sdl", "key", 67, 1)  # F10
    emu.tell("sdl", "focus", 0)
    emu.wait_event("vmSetPaused true", timeout=5)
    emu.tell("sdl", "focus", 1)
    emu.tell("sdl", "key", 67, 0)
    time.sleep(0.3)
    check("late keyboard release", [e for e in emu.events() if "vmSetPaused" in e], [])
    emu.stop()


test_pointer_game.needs_bios = True
test_pointer_game.settings = [("Hotkeys", "TogglePause",
                               "Pointer-0/X+\nTogglePause = Pointer-0/WheelY-\nTogglePause = Pointer-0/Button0"
                               "\nTogglePause = Keyboard/F10")]


def test_game_input(setup, emu):
    """Who gets the controller in a game. The game's side is seen by a hotkey on the bottom button."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("sdl", "attach")
    device = emu.wait_event("onDevice .* 'Test pad' .* true$").split(" onDevice ")[1].split()[0]
    emu.boot(setup)

    def tap(button):
        emu.tell("sdl", "button", button, 1)
        time.sleep(0.2)
        emu.tell("sdl", "button", button, 0)
        time.sleep(0.3)

    emu.tell("visible", 0, 0)
    time.sleep(0.2)
    emu.events()
    tap(0)
    emu.wait_event("vmSetPaused true")
    tap(0)
    emu.wait_event("vmSetPaused false")

    emu.tell("visible", 1, 0)
    emu.events()
    tap(0)
    check("with the UI visible", [e.split(" ", 1)[1].replace("Thread ", "") for e in emu.events()
                                  if "onDiscProgramStarted" not in e],
          ["onKey %s 0x401 96 down 0" % device, "onKey %s 0x401 96 up 0" % device])

    # The guide button is bound to nothing here.
    emu.tell("visible", 0, 0)
    time.sleep(0.2)
    emu.events()
    tap(5)
    events = emu.events()
    check("guide", [e for e in events if "openPauseMenu" in e or "110 down" in e][0].endswith("openPauseMenu"), True)
    emu.stop()


test_game_input.needs_bios = True
test_game_input.settings = [("InputSources", "SDL", "true"),
                            ("Hotkeys", "TogglePause", "SDL-0/FaceSouth\nTogglePause = SDL-1/FaceSouth")]


def check_big_picture(emu):
    wait_for("Big Picture", lambda: emu.pine.command(0x17, struct.pack("<I", 7) + b"landing").get("ok"))
    image = emu.shot()
    if len({image.at(x / 20, y / 20) for x in range(20) for y in range(20)}) < 5:
        raise Failure("Big Picture shows nothing")


def test_legacy_big_picture(setup, emu):
    """An explicit Big Picture launch bypasses the installed Native Image."""
    emu.connect_pine()
    check_big_picture(emu)
    with open(f"/proc/{emu.process.pid}/maps") as maps:
        check("Native Image loaded", os.path.realpath(os.path.join(setup.ui, "libui.so")) in maps.read(), False)
    emu.stop()


test_legacy_big_picture.args = ["-bigpicture"]
test_legacy_big_picture.settings = [("UI", "StartBigPictureMode", "false")]


def test_java_fails(setup, emu):
    """Big Picture takes over when Java does not start."""
    emu.connect_pine()
    wait_for("the reason in the log", lambda: "JNI_CreateJavaVM" in emu.log())
    check_big_picture(emu)
    emu.stop()


def test_exit_with_controller(setup, emu):
    """The process exits cleanly with an open controller."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.tell("sdl", "attach")  # an open controller must not be in the way
    emu.wait_event("onDevice .* 'Test pad' .* true$")
    emu.tell("exit")
    emu.stop(0)


def test_save_slots(setup, emu):
    """The app's slot 0 is the core's slot 1."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.boot(setup)
    emu.tell("visible", 0, 0)
    wait_for("a name for the states", lambda: emu.tell("slot", 0) != "null", 120)
    path = emu.tell("slot", 0)
    if not path.endswith(").01.p2s"):
        raise Failure("slot 0 is " + path)
    check("load from an empty slot", emu.tell("load", 0), "false")
    check("save", emu.tell("save", 0), "true")
    check("the file", os.path.exists(path), True)
    check("load", emu.tell("load", 0), "true")
    emu.wait_event("onStateLoaded")
    frames = int(emu.tell("frames"))
    wait_for("the game to go on", lambda: int(emu.tell("frames")) > frames + 10)
    emu.stop()


test_save_slots.needs_game = True


def test_panel(setup, emu):
    """Request a game sample only after boot, then close the game and reject its stale frame."""
    emu.connect_ui()
    emu.wait_event("gpuDraw new")
    emu.boot(setup)
    emu.tell("visible", 0, 0)

    def reading():
        game, generation, valid, scene = map(int, emu.tell("panel").split())
        return (game, generation, valid, scene) if generation else None

    check("no sample before requesting one", reading(), None)
    game, generation, _, scene = wait_for("a panel sample for the running game", reading, 120)
    print("    panel id %d, generation %d" % (game, generation))
    if setup.gt4_state:
        # GamePanels::Game reserves zero for None, then follows Panel.def files in path order.
        games = ["None"]
        for path in sorted(glob.glob(os.path.join(SOURCE, "panels", "*", "Panel.def"))):
            with open(path, encoding="utf-8") as definitions:
                games.extend(re.findall(r"^\s*PANEL\(\s*(\w+)\s*,", definitions.read(), re.MULTILINE))
        check("US GT4", game, games.index("GranTurismo4"))
        slot = emu.tell("slot", 0)
        check("private test slot", os.path.commonpath([emu.data, os.path.realpath(slot)]), emu.data)
        shutil.copyfile(setup.gt4_state, slot)
        check("load race", emu.tell("load", 0), "true")
        emu.wait_event("onStateLoaded")

        def race():
            sample = reading()
            return sample if sample and sample[0] == game and sample[1] != generation and sample[2] else None

        wait_for("new race reading", race, 60)
        check("stale picture", emu.tell("outline", game, generation, scene), "2 none")
        # Like PictureSearch, give the game time to load the map after the gauges become valid.
        for delay in (0, 2, 4):
            time.sleep(delay)
            _, current, _, track = wait_for("current race reading", race, 10)
            outline = emu.tell("outline", game, current, track)
            if outline != "2 none":
                break
        print("    track picture:", outline)
        check("track", outline.split()[:2], ["0", "outline"])
    emu.tell("shutdown")
    wait_for("VM shutdown", lambda: emu.tell("active") == "false")
    wait_for("panel cleared", lambda: reading() is None)
    emu.stop()


test_panel.needs_game = True


def test_command_line_game(setup, emu):
    """A game from the command line starts no Java. The guide button does."""
    emu.connect_pine()
    wait_for("the game", lambda: emu.stats()["frame_number"] > 30, 120)
    if "Java started" in emu.log():
        raise Failure("Java runs before it was asked for")
    check("overlay calls", emu.stats()["overlay_client_calls"], 0)
    emu.stop()


test_command_line_game.args = ["--bios-only"]
test_command_line_game.needs_bios = True


def test_command_line_menu(setup, emu):
    """The guide button in a game from the command line starts Java and opens the menu; then the library follows."""
    emu.connect_pine()
    wait_for("the game", lambda: emu.stats()["frame_number"] > 60, 120)
    open(os.path.join(emu.runtime, "guide"), "w").close()
    emu.connect_ui()
    seen = []
    emu.wait_event("openPauseMenu", seen)
    emu.wait_event("gpuDraw new", seen)
    check("run", [e for e in seen if " run " in e], ["main run %dx%d 30.0 library=false" % (WIDTH, HEIGHT)])
    adopted = [e for e in seen if "adoptGame" in e]
    check("adopted", len(adopted), 1)
    check("external launcher", adopted[0].endswith("externalLauncher=true"), True)
    near("the menu", emu.shot().at(0.25, 0.1), RED)

    emu.tell("pause")
    emu.wait_event("vmSetPaused true")
    emu.tell("resume")
    emu.wait_event("vmSetPaused false")

    # Leaving the game does not end the program, which now has a library to show.
    emu.tell("shutdown")
    wait_for("the end of the game", lambda: emu.tell("active") == "false")
    emu.tell("visible", 1, 1)
    version = int(emu.tell("redraw"))
    check_picture(emu.shot(), version)
    emu.boot(setup)
    emu.stop()


test_command_line_menu.args = ["--bios-only"]
test_command_line_menu.env = {"LD_PRELOAD": "@UI@/testsdl.so"}
test_command_line_menu.needs_bios = True


def test_natives(setup, emu):
    """Both NativeApp and the Linux host interface must survive link-time optimization."""
    sys.path.insert(0, os.path.join(SOURCE, "platforms/linux/tools"))
    from stage_ui import check_exports
    check_exports(setup.program)


test_natives.static = True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--jdk", required=True, help="GraalVM JDK 25")
    parser.add_argument("--lib", help="directory with the Skia and Kotlin jars")
    parser.add_argument("--bios-dir")
    parser.add_argument("--game", help="a disc image or ELF to boot in place of the BIOS")
    parser.add_argument("--gt4-state", help="US Gran Turismo 4 race state to check panel data and the track image")
    parser.add_argument("--icd", help="Vulkan driver JSON (default: lavapipe; none: the system's)")
    parser.add_argument("--set", action="append", default=[], metavar="SECTION:KEY=VALUE",
                        help="a setting for every test, e.g. EmuCore/GS:UseDebugDevice=true for Vulkan validation")
    parser.add_argument("--work", help="where the temporary directory goes")
    parser.add_argument("--keep", action="store_true", help="keep it: logs, settings and screenshots")
    parser.add_argument("tests", nargs="*", help="names without test_ (default: all)")
    args = parser.parse_args()

    tests = {name[5:]: function for name, function in globals().items() if name.startswith("test_")}
    setup = Setup(args)
    failed = 0
    for name in args.tests or tests:
        function = tests[name]
        if getattr(function, "needs_bios", False) and not setup.bios_dir:
            print("skip %s (no --bios-dir)" % name)
            continue
        if getattr(function, "needs_game", False) and not (setup.bios_dir and setup.game):
            print("skip %s (no --game, or no --bios-dir)" % name)
            continue
        emu = None
        try:
            setup.install_image(function == test_java_fails)
            if not getattr(function, "static", False):
                extra = [tuple(re.fullmatch(r"(.*?):(.*?)=(.*)", s).groups()) for s in args.set]
                emu = Emulator(setup, name, getattr(function, "args", ()), extra + list(getattr(function, "settings", ())),
                               getattr(function, "env", None))
            function(setup, emu)
            print("ok   %s" % name)
        except Exception as e:
            failed += 1
            print("FAIL %s: %s" % (name, e if isinstance(e, Failure) else traceback.format_exc()))
        finally:
            if emu:
                emu.kill()
        sys.stdout.flush()
    if args.keep or failed:
        print("kept " + setup.work)
    else:
        shutil.rmtree(setup.work)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
