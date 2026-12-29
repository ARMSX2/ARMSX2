// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import com.armsx2.config.Settings
import com.armsx2.ui.settings.withSavedShaderPreset
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** What a preset saved from the shader parameter editor holds: the preset it is built on, and the values changed. */
class ShaderPresetSaveTest {
    @get:Rule val tmp = TemporaryFolder()

    private val root get() = File(tmp.root, "shaders")
    private lateinit var crt: File

    @Before fun aPackWithOnePreset() {
        crt = File(root, "pack/crt.slangp").apply { parentFile!!.mkdirs(); writeText("shaders = 3\n") }
    }

    private fun mine(name: String) = File(root, "My Presets/$name.slangp")

    private fun save(name: String, base: File, vararg values: Pair<String, Float>) =
        assertEquals(mine(name).absolutePath, ShaderParams.savePreset(root, name, base.path, mapOf(*values)))

    /** The presets [preset] is built on, nearest first. */
    private fun builtOn(preset: File): List<String> {
        val chain = mutableListOf<File>()
        var at: File? = preset
        while (at != null && at.canonicalFile !in chain) {
            chain += at.canonicalFile
            at = Regex("#reference \"(.*)\"").find(at.readText())?.let { at!!.parentFile!!.resolve(it.groupValues[1]) }
        }
        return chain.drop(1).map { it.name }
    }

    /** The values [preset] sets itself. A name given twice fails. */
    private fun values(preset: File): Map<String, String> =
        Regex("(?m)^(\\S+) = \"(.*)\"$").findAll(preset.readText()).map { it.groupValues[1] to it.groupValues[2] }.toList()
            .also { assertEquals(it.map { (name, _) -> name }.distinct(), it.map { (name, _) -> name }) }.toMap()

    @Test fun aNewPresetIsBuiltOnTheOneInTheEditor() {
        save("my crt", crt, "GAMMA" to 2.2f)
        assertEquals("#reference \"../pack/crt.slangp\"\n\nGAMMA = \"2.200000\"\n", mine("my crt").readText())
        save("brighter", mine("my crt"), "GAMMA" to 2.5f)
        assertEquals(listOf("my crt.slangp", "crt.slangp"), builtOn(mine("brighter")))
        assertEquals(mapOf("GAMMA" to "2.200000"), values(mine("my crt")))
    }

    @Test fun savingAPresetUnderItsOwnNameKeepsItsShaderAndItsOtherValues() {
        save("my crt", crt, "GAMMA" to 2.2f, "MASK" to 1f)
        save("my crt", mine("my crt"), "GAMMA" to 2.5f, "GLOW" to 0.5f)
        assertEquals(listOf("crt.slangp"), builtOn(mine("my crt")))
        assertEquals(mapOf("GAMMA" to "2.500000", "MASK" to "1.000000", "GLOW" to "0.500000"), values(mine("my crt")))
    }

    @Test fun savingOverThePresetThisOneIsBuiltOnKeepsBoth() {
        save("my crt", crt, "GAMMA" to 2.2f, "MASK" to 1f, "GLOW" to 0.1f)
        save("night", mine("my crt"), "MASK" to 3f, "GLOW" to 0.2f)
        save("later", mine("night"), "GLOW" to 0.3f)
        save("my crt", mine("later"), "HALO" to 4f)
        assertEquals(listOf("crt.slangp"), builtOn(mine("my crt")))
        assertEquals(
            mapOf("GAMMA" to "2.200000", "MASK" to "3.000000", "GLOW" to "0.300000", "HALO" to "4.000000"),
            values(mine("my crt")),
        )
        assertEquals(listOf("my crt.slangp", "crt.slangp"), builtOn(mine("night")))
    }

    @Test fun theOwnNameInOtherCaseIsTheSamePreset() {
        // A phone's shared storage and an SD card take the two names for one file.
        save("my crt", crt, "GAMMA" to 2.2f, "MASK" to 1f)
        save("My CRT", mine("my crt"), "GAMMA" to 2.5f)
        assertEquals(listOf("crt.slangp"), builtOn(mine("My CRT")))
        assertEquals(mapOf("GAMMA" to "2.500000", "MASK" to "1.000000"), values(mine("My CRT")))
    }

    @Test fun aPresetPutThereByHandKeepsWhatItSays() {
        mine("own").apply { parentFile!!.mkdirs() }.writeText("shaders = \"1\"\r\nshader0 = a.slang\r\n// warm\r\nGAMMA = 2.2 // was 2.4\r\n")
        save("own", mine("own"), "GAMMA" to 2.5f, "MASK" to 1f)
        assertEquals(
            "shaders = \"1\"\nshader0 = a.slang\n// warm\nGAMMA = \"2.500000\"\nMASK = \"1.000000\"\n",
            mine("own").readText(),
        )
    }

    @Test fun savingOverAnotherPresetReplacesIt() {
        val lcd = File(root, "pack/lcd.slangp").apply { writeText("shaders = 1\n") }
        save("mine", crt, "GAMMA" to 2.2f)
        save("mine", lcd, "MASK" to 1f)
        assertEquals("#reference \"../pack/lcd.slangp\"\n\nMASK = \"1.000000\"\n", mine("mine").readText())
        assertEquals(listOf("mine.slangp"), mine("mine").parentFile!!.list()!!.toList())
    }

    @Test fun theSavedPresetIsUsedWithoutTheChangesItNowHolds() {
        val old = Settings().let {
            it.copy(graphics = it.graphics.copy(shaderChainPreset = "/crt", shaderChainParams = mapOf("/mine" to mapOf("GAMMA" to 2.2f), "/crt" to mapOf("MASK" to 1f))))
        }
        for (preset in listOf("/mine", "/crt")) {
            val now = old.withSavedShaderPreset(preset).graphics
            assertEquals(preset, now.shaderChainPreset)
            assertEquals(old.graphics.shaderChainParams - preset, now.shaderChainParams)
        }
    }
}
