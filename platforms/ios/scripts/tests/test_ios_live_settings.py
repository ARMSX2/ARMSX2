"""What changes in a running game, and what a reset puts back."""

import re
import unittest

from ios_source import block, bridge_text, read, swift, without_comments


class AudioReachesTheRunningGame(unittest.TestCase):
    def test_audio_output_keys_apply_live(self):
        setting = without_comments(read(swift("Setting.swift")))
        live = re.search(r"self\.appliesLive = (.*)", setting).group(1)
        self.assertIn('"EmuCore/GS"', live)
        self.assertIn('"SPU2/Output"', live)

    def test_the_channel_swap_is_handed_over(self):
        apply = block(without_comments(bridge_text()), "+ (void)applyGraphicsSettingsNow")
        self.assertIn("SPU2::SetSwapChannels(", apply, "the core reads the swap only at a reset")


class EmulatorVolume(unittest.TestCase):
    def test_it_leaves_the_fast_forward_volume_alone(self):
        setter = block(without_comments(bridge_text()), "+ (void)setEmulatorVolumePercent:")
        self.assertIn("StandardVolume", setter)
        self.assertNotIn("FastForwardVolume", setter)

    def test_the_bridge_and_the_slider_end_at_the_same_volume(self):
        text = without_comments(bridge_text())
        top = re.search(r"ARMSX2MaxAudioVolumePercent = (\d+)",
                        read(swift("SettingsStore+Ranges.swift").parents[2] / "Bridge/ARMSX2BridgeInternal.h")).group(1)
        self.assertIn(f"emulatorVolumeRange = 0...{top}", read(swift("SettingsStore+Ranges.swift")))
        self.assertNotRegex(text, r"ARMSX2ClampInt\([^;]*0,\s*ARMSX2DefaultAudioVolumePercent\)")


class CheatsDuringAGame(unittest.TestCase):
    def test_the_games_settings_are_read_again(self):
        self.assertIn("ARMSX2RequestPerGameSettingsReload();",
                      block(without_comments(bridge_text()), "+ (void)reloadPatches"))


class Layouts(unittest.TestCase):
    def test_reset_everything_drops_the_chosen_layout(self):
        reset = block(without_comments(read(swift("SettingsStore+Defaults.swift"))), "func resetAllDefaults(")
        self.assertIn("PadLayoutPresetStore.shared.globalPresetID = nil", reset)

    def test_a_reinstalled_skin_keeps_a_layout_the_player_changed(self):
        retire = block(without_comments(read(swift("VPadSkinLibraryStore.swift"))), "private func retireReplacedSkin(")
        self.assertIn("$0.updatedAt > $0.createdAt", retire)
        self.assertRegex(retire, r"if !keepsLayout,\s*let oldPresetID")
        self.assertRegex(retire, r"if keepsLayout \{\s*layoutPresets\.makeNameUnique\(id: oldPresetID\)\s*\} else \{"
                                 r"\s*try\? layoutPresets\.deletePreset")


if __name__ == "__main__":
    unittest.main()
