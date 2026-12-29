"""The core has one disc reader, so nothing may open an image while a game starts, runs or closes."""

import unittest

from ios_source import BRIDGE_DIR, RUNTIME_DIR, at, block, bridge_text, read, without_comments


class DiscReader(unittest.TestCase):
    def test_a_boot_is_visible_before_its_request_clears(self):
        """A scan waiting for the lock in between would open its image under the game that starts."""
        source = without_comments(read(RUNTIME_DIR / "SceneDelegate+VMThread.mm"))
        locked = block(source[at(source, "while (true) {", "boot loop") + len("while (true) {"):], "{")
        self.assertIn("std::unique_lock<std::mutex> lk(s_vmMutex);", locked)
        active = at(locked, "s_vmThreadActive.store(true", "locked block")
        self.assertLess(active, at(locked, "s_requestVMBoot.store(false)", "locked block"))
        waits = at(source, "readLock(s_discReadMutex)", "boot loop")
        self.assertLess(at(source, "s_vmThreadActive.store(true", "boot loop"), waits)
        self.assertLess(waits, at(source, "ARMSX2ResolveBootSettingsForISO(", "boot loop"))

    def test_only_the_guarded_helper_and_the_boot_read_an_image(self):
        users = {path.name for folder in (BRIDGE_DIR, RUNTIME_DIR) for path in folder.glob("*.mm")
                 if "GameList::PopulateEntryFromPath(" in without_comments(read(path))}
        self.assertEqual(users, {"ARMSX2BridgeInternal.mm", "RuntimeSettings.mm"})
        helper = block(without_comments(bridge_text()), "BOOL ARMSX2PopulateGameListEntryForISO(")
        self.assertLess(at(helper, "readLock(s_discReadMutex)", "helper"),
                        at(helper, "GameList::PopulateEntryFromPath(", "helper"))


if __name__ == "__main__":
    unittest.main()
