"""A slow or stale save-state task can't write into a dead frame, another game, or an empty slot."""

import unittest

from ios_source import RUNTIME_DIR, block, bridge_text, read, without_comments


HOST = RUNTIME_DIR / "HostImpls.mm"
MAIN = RUNTIME_DIR / "IOSRuntime.mm"
SCENE = RUNTIME_DIR / "SceneDelegate+VMThread.mm"


class SaveStateFileRules(unittest.TestCase):
    """RunOnCPUThread gave up after 1 s and left the task queued. The save then ran anyway and
    wrote its result through the caller's dead stack frame, or ran in the next game's session."""

    def test_a_timed_out_task_is_dropped_or_waited_for(self):
        run = block(without_comments(read(HOST)), "void RunOnCPUThread(")
        self.assertIn("if (!task->started)", run)
        self.assertIn("task->cancelled = true;", run)
        self.assertIn("task->cv.wait(lock", run)

    def test_the_queue_skips_cancelled_tasks(self):
        drain = block(without_comments(read(MAIN)), "void ARMSX2DrainCPUThreadTasks()")
        self.assertIn("!task->cancelled", drain)

    def test_tasks_do_not_survive_the_vm(self):
        scene = without_comments(read(SCENE))
        after_stop = scene[scene.find("VMManager::Shutdown(false);"):]
        self.assertIn("ARMSX2DiscardCPUThreadTasks();", after_stop)

    def test_saves_check_the_game_and_keep_the_old_state(self):
        bridge = without_comments(bridge_text())
        save = block(bridge, "static void ARMSX2WriteSaveState(")
        self.assertIn("ARMSX2SaveStateIdentityMatches(serial, crc)", save)
        self.assertIn("if (!result && existed)", save)
        restore = block(bridge, "static void ARMSX2RestoreSaveStateBackup(")
        self.assertIn("RENAME_EXCL", restore)

    def test_auto_save_writes_only_its_own_slot(self):
        """Nobody asked for an auto-save, so it must never land in a slot the player saved to, and
        it checks the memory cards on the CPU thread, at the moment it saves."""
        bridge = without_comments(bridge_text())
        auto = block(bridge, "+ (void)autoSaveLeavingGame:")
        self.assertIn("ARMSX2WriteSaveState(VMManager::SAVESTATE_SLOT_AUTOSAVE, true,", auto)
        save = block(bridge, "static void ARMSX2WriteSaveState(")
        cpu = save[save.find("Host::RunOnCPUThread("):]
        self.assertIn("FileMcd_IsAutoEjecting()", cpu)
        self.assertIn("MemcardBusy::IsBusy()", cpu)

    def test_a_damaged_state_is_refused_before_the_game_is_touched(self):
        load = block(without_comments(bridge_text()), "+ (void)loadStateFromSlot:")
        self.assertLess(load.index("if (!ARMSX2SaveStateIsIntact(targetPath))"), load.index("Host::RunOnCPUThread("))

    def test_a_load_that_reset_the_game_goes_back_before_the_undo_is_deleted(self):
        load = block(without_comments(bridge_text()), "+ (void)loadStateFromSlot:")
        failed = load[load.index("VMManager::LoadStateFromSlot("):]
        # At once it would run before the reset, which waits until the game has left Execute().
        again = block(failed, "VMManager::RunAtExecutionBoundary(")
        self.assertLess(again.index("VMManager::LoadState(undoPath"), again.index("removeItemAtPath:undoPath"))


if __name__ == "__main__":
    unittest.main()
