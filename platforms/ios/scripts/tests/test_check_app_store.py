"""Tests for check_app_store.py App Store compliance checks."""

import io
import os
import plistlib
import re
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest import mock

SCRIPTS_DIR = Path(__file__).resolve().parents[1]
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import check_app_store  # noqa: E402


def _clean_info():
    return {
        "CFBundleExecutable": "ARMSX2iOS",
        "CFBundleDisplayName": "ARMSX2",
        "CFBundleShortVersionString": "2.6.1",
        "CFBundleIcons": {
            "CFBundlePrimaryIcon": {"CFBundleIconName": "AppIcon"},
            "CFBundleAlternateIcons": {"AltIcon": {"CFBundleIconFiles": ["AltIcon"]}},
        },
        "LSApplicationQueriesSchemes": ["https"],
    }


def _make_clean_bundle(root, info=None, binary_bytes=b"clean binary payload"):
    app = Path(root) / "ARMSX2iOS.app"
    app.mkdir(parents=True, exist_ok=True)
    info = info if info is not None else _clean_info()
    with open(app / "Info.plist", "wb") as fh:
        plistlib.dump(info, fh)
    (app / info["CFBundleExecutable"]).write_bytes(binary_bytes)
    (app / "Assets.car").write_bytes(b"car")
    privacy = {
        "NSPrivacyAccessedAPITypes": [
            {"NSPrivacyAccessedAPIType": "NSPrivacyAccessedAPICategory" + cat}
            for cat in ("FileTimestamp", "SystemBootTime", "DiskSpace", "UserDefaults")
        ]
    }
    with open(app / "PrivacyInfo.xcprivacy", "wb") as fh:
        plistlib.dump(privacy, fh)
    _write_texts(app, {"Settings": "Einstellungen"})
    return app


def _write_texts(app, texts):
    (app / "de.lproj").mkdir(exist_ok=True)
    (app / "de.lproj" / "Localizable.strings").write_bytes(plistlib.dumps(texts, fmt=plistlib.FMT_BINARY))


def _mock_run(nm_output=b"_printf\n_malloc\n", otool_output=b"    ret\n"):
    def fake_run(*cmd):
        if cmd[:2] == ("xcrun", "nm"):
            return nm_output
        if cmd[:2] == ("xcrun", "otool"):
            return otool_output
        raise AssertionError("unexpected command: %r" % (cmd,))

    return fake_run


class CheckAppStoreTests(unittest.TestCase):
    def test_case_insensitive_forbidden_strings(self):
        cases = [
            ("xpc_pipe_", b"call xpc_pipe_routine"),
            ("xpc_pipe_", b"CALL XPC_PIPE_ROUTINE"),
            ("/var/jb", b"path /var/jb/usr/lib"),
            ("/var/jb", b"PATH /VAR/JB/USR/LIB"),
            ("iokit.framework/iokit", b"/System/Library/Frameworks/IOKit.framework/IOKit"),
            ("iokit.framework/iokit", b"/system/library/frameworks/iokit.framework/iokit"),
            ("pthread_jit_write_protect_np", b"pthread_jit_write_protect_np"),
            ("pthread_jit_write_protect_np", b"PTHREAD_JIT_WRITE_PROTECT_NP"),
            ("stikdebug", b"stikdebug"),
            ("stikdebug", b"StikDebug"),
            ("stikdebug", b"AutoOpenStikDebug"),
            ("stikjit", b"StikJIT"),
            ("stosdebug", b"StosDebug"),
            ("livecontainer", b"LiveContainer"),
            ("altstore", b"AltStore"),
            ("sidestore", b"SideStore"),
            ("jit script", b"JIT Script"),
            ("after the jit", b"after the JIT"),
            ("match the stikdebug", b"Match the StikDebug"),
            ("map_jit_probe", b"MAP_JIT_PROBE"),
            ("jit session expired", b"JIT session expired"),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "ARMSX2iOS"
            with mock.patch.object(check_app_store, "run", side_effect=_mock_run()):
                for expected_needle, payload in cases:
                    binary.write_bytes(payload)
                    problems = list(check_app_store.check_binary(str(binary)))
                    self.assertTrue(
                        any(
                            p.lower() == ("holds the text %r" % expected_needle.lower())
                            for p in problems
                        ),
                        "expected %r to flag %r, got %r" % (payload, expected_needle, problems),
                    )

    def test_forbidden_undefined_symbols(self):
        symbols = [
            "_syscall",
            "_csops",
            "_vm_remap",
            "_bootstrap_port",
            "_xpc_dictionary_create_empty",
            "_OBJC_CLASS_$_AVCaptureDevice",
            "_OBJC_CLASS_$_CBCentralManager",
            "_task_set_exception_ports",
            "_mach_vm_remap",
            "_ptrace",
            "_pthread_jit_write_protect_np",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "ARMSX2iOS"
            binary.write_bytes(b"clean")
            for sym in symbols:
                with mock.patch.object(
                    check_app_store, "run", side_effect=_mock_run(nm_output=(sym + "\n").encode())
                ):
                    problems = list(check_app_store.check_binary(str(binary)))
                    self.assertIn("links " + sym, problems)

    def test_brk_trap_instructions_detected(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "ARMSX2iOS"
            binary.write_bytes(b"clean")
            otool = b"0000000100001000\tbrk\t#0x69\n0000000100001004\tbrk\t#0xf00d\n"
            with mock.patch.object(
                check_app_store, "run", side_effect=_mock_run(otool_output=otool)
            ):
                problems = list(check_app_store.check_binary(str(binary)))
            self.assertEqual(problems, ["has brk #0x69", "has brk #0xf00d"])

    def test_forbidden_entitlements_signed(self):
        forbidden = [
            "com.apple.security.cs.allow-jit",
            "com.apple.security.cs.allow-unsigned-executable-memory",
            "dynamic-codesigning",
            "com.apple.developer.kernel.extended-virtual-addressing",
            "get-task-allow",
        ]
        for key in forbidden:
            xml = plistlib.dumps({key: True})
            proc = subprocess.CompletedProcess(["codesign"], 0, stdout=xml, stderr=b"")
            with mock.patch.object(check_app_store.subprocess, "run", return_value=proc):
                problems = list(check_app_store.check_entitlements("/tmp/App.app", None))
            self.assertEqual(problems, ["is signed with " + key])

    def test_allowed_entitlements_pass(self):
        xml = plistlib.dumps({"get-task-allow": False, "application-identifier": "TEAM.com.app"})
        proc = subprocess.CompletedProcess(["codesign"], 0, stdout=xml, stderr=b"")
        with mock.patch.object(check_app_store.subprocess, "run", return_value=proc):
            problems = list(check_app_store.check_entitlements("/tmp/App.app", None))
        self.assertEqual(problems, [])

    def test_unsigned_project_pbxproj_entitlements(self):
        proc = subprocess.CompletedProcess(["codesign"], 1, stdout=b"", stderr=b"not signed")
        with tempfile.TemporaryDirectory() as tmp:
            pbx = Path(tmp) / "project.pbxproj"
            pbx.write_text("CODE_SIGN_ENTITLEMENTS = ARMSX2/Entitlements.plist;\n", encoding="utf-8")
            with mock.patch.object(check_app_store.subprocess, "run", return_value=proc):
                problems = list(check_app_store.check_entitlements("/tmp/App.app", str(pbx)))
            self.assertEqual(problems, ["the project signs with Entitlements.plist"])

            pbx.write_text("PRODUCT_BUNDLE_IDENTIFIER = com.armsx2.ios;\n", encoding="utf-8")
            with mock.patch.object(check_app_store.subprocess, "run", return_value=proc):
                problems = list(check_app_store.check_entitlements("/tmp/App.app", str(pbx)))
            self.assertEqual(problems, [])

    def test_ls_application_queries_schemes_rejected_case_insensitively(self):
        rejected = ["stikdebug", "StikDebug", "stikjit", "altstore", "AltStore-beta", "sidestore", "SideStore"]
        with tempfile.TemporaryDirectory() as tmp:
            info = _clean_info()
            info["LSApplicationQueriesSchemes"] = rejected + ["mailto"]
            app = _make_clean_bundle(tmp, info=info)
            problems = list(check_app_store.check_bundle(str(app), info))
            self.assertEqual(
                problems,
                ["Info.plist asks for the scheme " + s for s in rejected],
            )

    def test_clean_synthetic_bundle_passes_main(self):
        xml = plistlib.dumps({"get-task-allow": False})
        proc = subprocess.CompletedProcess(["codesign"], 0, stdout=xml, stderr=b"")
        with tempfile.TemporaryDirectory() as tmp:
            app = _make_clean_bundle(tmp)
            out = io.StringIO()
            with (
                mock.patch.object(check_app_store, "run", side_effect=_mock_run()),
                mock.patch.object(check_app_store.subprocess, "run", return_value=proc),
                redirect_stdout(out),
            ):
                rc = check_app_store.main([str(app)])
            self.assertEqual(rc, 0)
            self.assertEqual(out.getvalue().strip(), "App Store check: passed")

    def test_a_build_with_ps2_mode_may_name_it(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = _make_clean_bundle(tmp)
            _write_texts(app, {"PS2 Mode": "PS2-Modus"})
            self.assertEqual(len(self._texts(app)), 1)
            (app / "icon_shapes.txt").write_bytes(b"")
            self.assertEqual(self._texts(app), [])

    @staticmethod
    def _texts(app):
        return list(check_app_store.check_texts(str(app), str(app / "ARMSX2iOS")))

    def test_language_files_hold_no_texts_of_what_the_build_leaves_out(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = _make_clean_bundle(tmp, binary_bytes=b"Without JIT, VU1 is exact.")
            for texts, found in (
                ({"Without JIT, VU1 is exact.": "Ohne JIT ist VU1 genau."}, 0),
                ({"Index jitter": "Schwankung"}, 0),
                ({"JIT Off": "JIT aus"}, 1),
                ({"Open it": "\u00d6ffne StikDebug"}, 1),
                ({"Tip the creator \u2197": "Trinkgeld \u2197"}, 1),
                ({"From the Apollo Save Database.": "Von dort."}, 1),
            ):
                _write_texts(app, texts)
                self.assertEqual(len(self._texts(app)), found, texts)
            (app / "de.lproj" / "Localizable.strings").unlink()
            self.assertEqual(len(self._texts(app)), 1)

    def test_dirty_synthetic_bundle_fails_main(self):
        xml = plistlib.dumps({"com.apple.developer.kernel.extended-virtual-addressing": True})
        proc = subprocess.CompletedProcess(["codesign"], 0, stdout=xml, stderr=b"")
        with tempfile.TemporaryDirectory() as tmp:
            info = _clean_info()
            info["LSApplicationQueriesSchemes"] = ["AltStore"]
            app = _make_clean_bundle(tmp, info=info, binary_bytes=b"LiveContainer")
            _write_texts(app, {"PS2 Mode": "PS2-Modus"})
            out = io.StringIO()
            with (
                mock.patch.object(
                    check_app_store,
                    "run",
                    side_effect=_mock_run(nm_output=b"_ptrace\n"),
                ),
                mock.patch.object(check_app_store.subprocess, "run", return_value=proc),
                redirect_stdout(out),
            ):
                rc = check_app_store.main([str(app)])
            self.assertEqual(rc, 1)
            text = out.getvalue()
            self.assertIn("error: App Store check: links _ptrace", text)
            self.assertIn("error: App Store check: de.lproj/Localizable.strings names PS2 Mode, which it doesn't have", text)
            self.assertIn("error: App Store check: holds the text 'livecontainer'", text)
            self.assertIn("error: App Store check: Info.plist asks for the scheme AltStore", text)
            self.assertIn(
                "error: App Store check: is signed with com.apple.developer.kernel.extended-virtual-addressing",
                text,
            )

    def test_main_wrong_arg_count_returns_2(self):
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(check_app_store.main([]), 2)
            self.assertEqual(check_app_store.main(["a", "b", "c"]), 2)

    def test_xcode_post_build_env_fallback_resolves_bundle(self):
        xml = plistlib.dumps({"get-task-allow": False})
        proc = subprocess.CompletedProcess(["codesign"], 0, stdout=xml, stderr=b"")
        with tempfile.TemporaryDirectory() as tmp:
            app = _make_clean_bundle(tmp)
            escaped = str(Path(tmp) / "Release${EFFECTIVE_PLATFORM_NAME}" / "ARMSX2iOS.app")
            out = io.StringIO()
            env = {"TARGET_BUILD_DIR": tmp, "WRAPPER_NAME": "ARMSX2iOS.app"}
            with (
                mock.patch.dict(os.environ, env, clear=False),
                mock.patch.object(check_app_store, "run", side_effect=_mock_run()),
                mock.patch.object(check_app_store.subprocess, "run", return_value=proc),
                redirect_stdout(out),
            ):
                rc = check_app_store.main([escaped])
            self.assertEqual(rc, 0)
            self.assertEqual(out.getvalue().strip(), "App Store check: passed")


class AppStoreSourceGuardsTests(unittest.TestCase):
    REPO_ROOT = Path(__file__).resolve().parents[4]

    def _read(self, relpath):
        return (self.REPO_ROOT / relpath).read_text(encoding="utf-8")

    def test_ios_cmake_does_not_link_opengles(self):
        cmake = self._read("platforms/ios/CMakeLists.txt")
        self.assertNotIn("-framework OpenGLES", cmake)

    def test_darwin_misc_guards_mach_exception_ports_for_app_store(self):
        darwin = self._read("common/Darwin/DarwinMisc.cpp")
        self.assertRegex(
            darwin,
            r"#if\s+!TARGET_OS_TV\s+&&\s+!defined\(ARMSX2_APP_STORE\)\s*\n\s*#define\s+USE_MACH_EXCEPTION_PORTS",
        )
        self.assertRegex(
            darwin,
            r"#if\s+!TARGET_OS_TV\s+&&\s+!defined\(ARMSX2_APP_STORE\)\s*\n\s*task_set_exception_ports\(",
        )

    def test_vtlb_guards_page_fault_handler_install(self):
        vtlb = self._read("pcsx2/vtlb.cpp")
        self.assertRegex(
            vtlb,
            re.compile(
                r"#ifndef\s+ARMSX2_APP_STORE\s*\n\s*if\s*\(SysMemory::HasCodeMemory\(\)\).*?PageFaultHandler::Install\(&error\)",
                re.DOTALL,
            ),
        )

    def test_recompiler_defaults_off_under_app_store(self):
        config = self._read("pcsx2/Pcsx2Config.cpp")
        m_cfg = re.search(
            r"Pcsx2Config::RecompilerOptions::RecompilerOptions\(\)\s*\{.*?\n\}",
            config,
            re.DOTALL,
        )
        self.assertIsNotNone(m_cfg)
        cfg_body = m_cfg.group(0)
        self.assertRegex(
            cfg_body,
            re.compile(
                r"#ifdef\s+ARMSX2_APP_STORE\b.*?"
                r"EnableEE\s*=\s*false;.*?"
                r"EnableIOP\s*=\s*false;.*?"
                r"EnableVU0\s*=\s*false;.*?"
                r"EnableVU1\s*=\s*false;.*?"
                r"EnableFastmem\s*=\s*false;.*?"
                r"#else",
                re.DOTALL,
            ),
        )

        scene = self._read("platforms/ios/Runtime/SceneDelegate.mm")
        self.assertRegex(
            scene,
            re.compile(
                r"#ifdef\s+ARMSX2_APP_STORE\b.*?"
                r'SetIntValue\("EmuCore/CPU",\s*"CoreType",\s*1\).*?'
                r'SetBoolValue\("EmuCore/CPU",\s*"UseArm64Dynarec",\s*false\).*?'
                r'SetBoolValue\("EmuCore/CPU/Recompiler",\s*"EnableEE",\s*false\).*?'
                r'SetBoolValue\("EmuCore/CPU/Recompiler",\s*"EnableIOP",\s*false\).*?'
                r'SetBoolValue\("EmuCore/CPU/Recompiler",\s*"EnableVU0",\s*false\).*?'
                r'SetBoolValue\("EmuCore/CPU/Recompiler",\s*"EnableVU1",\s*false\).*?'
                r'SetBoolValue\("EmuCore/CPU/Recompiler",\s*"EnableFastmem",\s*false\).*?'
                r"#else",
                re.DOTALL,
            ),
        )


if __name__ == "__main__":
    unittest.main()
