"""The VM thread names why a start failed, and GameSession picks the text by that name."""

import re
import unittest

from ios_source import RUNTIME_DIR, block, read, swift, without_comments


class BootFailureReasons(unittest.TestCase):
    def test_every_reason_has_its_text(self):
        thread = without_comments(read(RUNTIME_DIR / "SceneDelegate+VMThread.mm"))
        lines = [line for line in thread.splitlines()
                 if "bootFailure = " in line or "ARMSX2PostVMDidShutdown(" in line]
        sent = set(re.findall(r'@"(\w+)"', "\n".join(lines)))
        texts = block(without_comments(read(swift("GameSession.swift"))), "func presentBootFailure(")
        handled = set(re.findall(r'case "(\w+)"', texts))
        # A core reason has no text of its own and falls to the default.
        self.assertEqual(sent, handled | {"core"})


if __name__ == "__main__":
    unittest.main()
