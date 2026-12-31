#!/usr/bin/env python3
"""Fail when an App Store app still holds JIT code, private calls, sideload settings or texts about them.

    python3 check_app_store.py <ARMSX2iOS.app> [<project.pbxproj>]

A signed app is checked for its own entitlements. An unsigned one has none yet, so
pass the generated project to check which entitlements file it would be signed with.
"""

import glob
import os
import plistlib
import re
import subprocess
import sys

SYMBOLS = {
    "_syscall", "_csops", "_vm_remap", "_bootstrap_port", "_xpc_dictionary_create_empty",
    "_task_set_exception_ports", "_mach_vm_remap", "_ptrace", "_pthread_jit_write_protect_np",
    "_OBJC_CLASS_$_AVCaptureDevice", "_OBJC_CLASS_$_CBCentralManager",
}
# The full IOKit path, because SDL logs the plain word.
STRINGS = (
    "xpc_pipe_", "/var/jb", "iokit.framework/iokit", "pthread_jit_write_protect_np",
    "stikdebug", "stikjit", "stosdebug", "livecontainer", "altstore", "sidestore",
    "jit script", "after the jit", "match the stikdebug", "map_jit_probe",
    "jit session expired", "apollo save database", "tip the creator",
)
ENTITLEMENTS = (
    "cs.allow-jit", "allow-unsigned-executable-memory", "dynamic-codesigning",
    "extended-virtual-addressing",
)
PRIVACY = {"NSPrivacyAccessedAPICategory" + c for c in ("FileTimestamp", "SystemBootTime", "DiskSpace", "UserDefaults")}


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, check=True).stdout


def check_binary(path):
    undefined = set(run("xcrun", "nm", "-u", path).decode().split())
    if not undefined:
        yield "nm lists no undefined symbols, so it cannot be checked"
    yield from ("links " + s for s in sorted(undefined & SYMBOLS))
    with open(path, "rb") as fh:
        data = fh.read().lower()
    yield from ("holds the text %r" % s for s in STRINGS if s.lower().encode() in data)
    traps = set(re.findall(rb"\bbrk\s+#(0x69|0xf00d)\b", run("xcrun", "otool", "-tv", path)))
    yield from ("has brk #" + t.decode() for t in sorted(traps))


def check_bundle(app, info):
    yield from ("Info.plist asks for the scheme " + s for s in info.get("LSApplicationQueriesSchemes", [])
                if s.lower().startswith(("stik", "altstore", "sidestore")))
    if info.get("CFBundleDisplayName") != "ARMSX2":
        yield "the home screen name is %r, not the store's ARMSX2" % info.get("CFBundleDisplayName")
    icons = info.get("CFBundleIcons", {})
    if not icons.get("CFBundlePrimaryIcon", {}).get("CFBundleIconName"):
        yield "Info.plist has no CFBundleIconName"
    if not icons.get("CFBundleAlternateIcons"):
        yield "Info.plist lost the alternate icons"
    version = info.get("CFBundleShortVersionString", "")
    if not re.fullmatch(r"\d+(\.\d+){0,2}", version):
        yield "version %r is not only numbers and dots" % version
    if not os.path.exists(os.path.join(app, "Assets.car")):
        yield "no Assets.car"
    try:
        with open(os.path.join(app, "PrivacyInfo.xcprivacy"), "rb") as fh:
            declared = {t["NSPrivacyAccessedAPIType"] for t in plistlib.load(fh)["NSPrivacyAccessedAPITypes"]}
        yield from ("PrivacyInfo.xcprivacy lacks " + c for c in sorted(PRIVACY - declared))
    except FileNotFoundError:
        yield "no PrivacyInfo.xcprivacy"


def check_texts(app, binary):
    tables = sorted(glob.glob(os.path.join(app, "*.lproj", "*.strings")))
    if not tables:
        yield "no language files, so their texts cannot be checked"
    with open(binary, "rb") as fh:
        code = fh.read()
    # Only a build with PS2 Mode has the list.
    ps2_mode = os.path.exists(os.path.join(app, "icon_shapes.txt"))
    for table in tables:
        name = os.path.relpath(table, app)
        with open(table, "rb") as fh:
            texts = plistlib.load(fh)
        every = "\n".join([*texts, *texts.values()])
        yield from ("%s holds the text %r" % (name, s) for s in STRINGS if s in every.lower())
        yield from ("%s has %r, which the app never shows" % (name, key) for key in texts
                    if re.search(r"\bJIT\b", key) and key.encode() not in code)
        if not ps2_mode and "PS2 Mode" in every:
            yield "%s names PS2 Mode, which it doesn't have" % name


def check_entitlements(app, project):
    signed = subprocess.run(["codesign", "-d", "--entitlements", "-", "--xml", app], capture_output=True)
    if signed.returncode == 0:
        granted = plistlib.loads(signed.stdout) if signed.stdout else {}
        yield from ("is signed with " + k for k in granted
                    if k.endswith(ENTITLEMENTS) or (k.endswith("get-task-allow") and granted[k]))
    elif project:
        with open(project, encoding="utf-8") as fh:
            if re.search(r"CODE_SIGN_ENTITLEMENTS = .*Entitlements\.plist", fh.read()):
                yield "the project signs with Entitlements.plist"


def bundle_path(arg):
    build_dir = os.environ.get("TARGET_BUILD_DIR")
    wrapper = os.environ.get("WRAPPER_NAME")
    if not os.path.exists(arg) and build_dir and wrapper:
        return os.path.join(build_dir, wrapper)
    return arg


def main(argv):
    if not 1 <= len(argv) <= 2:
        print(__doc__.strip())
        return 2
    app = bundle_path(argv[0])
    with open(os.path.join(app, "Info.plist"), "rb") as fh:
        info = plistlib.load(fh)
    binary = os.path.join(app, info["CFBundleExecutable"])
    problems = [
        *check_binary(binary),
        *check_bundle(app, info),
        *check_texts(app, binary),
        *check_entitlements(app, argv[1] if len(argv) == 2 else None),
    ]
    for problem in problems:
        print("error: App Store check: " + problem)
    if not problems:
        print("App Store check: passed")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
