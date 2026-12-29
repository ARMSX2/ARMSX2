// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** Saved controller profiles, and their copies in the data folder, which bring them back when the folder is moved. */
class ControllerProfilesTest {
    @get:Rule val root = TemporaryFolder()

    private val folder get() = File(root.root, "inputprofiles")
    private val button = ControllerMappings.actions.first()

    private fun dataFolder(path: String?) = MainActivityRuntime::class.java.getDeclaredField("lastInitDataRoot")
        .apply { isAccessible = true }.set(null, path)

    @Before fun anEmptyDataFolder() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
        dataFolder(root.root.path)
    }

    @After fun noDataFolder() = dataFolder(null)

    /** Save under [name] a map with the first button on [key], which tells the profiles apart. */
    private fun save(name: String, key: Int) {
        ControllerMappings.bind(button, key)
        ControllerMappings.saveProfile(name, 0, null)
    }

    private fun keyOf(name: String): Int? {
        ControllerMappings.reset()
        return if (ControllerMappings.applyProfile(name, 0, null)) ControllerMappings.physicalFor(button) else null
    }

    /** The app with nothing but the data folder, as after it was moved to another phone. */
    private fun onAnotherPhone() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
    }

    private fun files() = folder.list()!!.sorted()

    @Test fun profilesWhoseNamesDifferOnlyInOtherLettersComeBack() {
        val names = listOf("سباق", "قتال", "レース")
        names.forEachIndexed { i, name -> save(name, 200 + i) }
        onAnotherPhone()
        assertEquals(names.sorted(), ControllerMappings.listProfiles().sorted())
        assertEquals(listOf(200, 201, 202), names.map(::keyOf))
    }

    @Test fun aNameIsTakenByASavedProfileAndByACopyInTheFolder() {
        assertEquals(false, ControllerMappings.isProfileNameTaken("Racing"))
        save("Racing", 200)
        for (prefs in listOf(MainActivityRuntime.prefs, FakeSharedPreferences())) {
            MainActivityRuntime.prefs = prefs
            val taken = listOf("Racing", " Racing ", "racing", "Race", "").filter(ControllerMappings::isProfileNameTaken)
            assertEquals(listOf("Racing", " Racing "), taken)
        }
    }

    @Test fun profilesWhoseNamesDifferOnlyInCaseHaveACopyEach() {
        // A phone's shared storage and an SD card take the two names for one file.
        save("GT", 200)
        save("gt", 201)
        assertEquals(2, files().map { it.lowercase() }.distinct().size)
    }

    @Test fun aCopyUnderItsNameAloneIsReadAndReplaced() {
        save("Racing", 200)
        val text = File(folder, files().single()).readText()
        folder.listFiles()!!.forEach { it.delete() }
        File(folder, "Racing.pad.json").writeText(text)
        onAnotherPhone()
        assertEquals(200, keyOf("Racing"))
        save("Other", 201)
        assertEquals(2, files().size)
        onAnotherPhone()
        assertEquals(listOf(200, 201), listOf("Racing", "Other").map(::keyOf))
    }

    @Test fun aFileWithANameInUseAndAnotherMapBecomesAnotherProfile() {
        for (ownFile in listOf(false, true)) {
            anEmptyDataFolder()
            folder.deleteRecursively()
            save("Racing", 200)
            val text = File(folder, files().single()).readText()
            assertEquals(1, Regex("\\b200\\b").findAll(text).count())
            File(folder, if (ownFile) files().single() else "friend.pad.json").writeText(text.replace("200", "201"))
            for (step in listOf({}, { save("Other", 202) }, ::onAnotherPhone, { save("Other", 202) })) {
                step()
                assertEquals(listOf("Racing", "Racing (2)"), ControllerMappings.listProfiles() - "Other")
                assertEquals(listOf(200, 201), listOf("Racing", "Racing (2)").map(::keyOf))
            }
            assertEquals(3, files().size)
        }
    }

    @Test fun aProfileThatCameFromAFileCanBeReplacedAndDeleted() {
        save("Racing", 200)
        val text = File(folder, files().single()).readText()
        File(folder, "friend.pad.json").writeText(text.replace("200", "201"))
        save("Racing (2)", 203)
        assertEquals(listOf(200, 203), listOf("Racing", "Racing (2)").map(::keyOf))
        ControllerMappings.deleteProfile("Racing (2)")
        assertEquals(listOf("Racing"), ControllerMappings.listProfiles())
        assertEquals(1, files().size)
    }

    @Test fun aCopyThatCanNoLongerBeReadStaysAndTheProfileGetsAnotherOne() {
        save("Racing", 200)
        val file = File(folder, files().single())
        val slip = file.readText().dropLast(2)
        file.writeText(slip)
        save("Racing", 201)
        assertEquals(slip, file.readText())
        onAnotherPhone()
        assertEquals(201, keyOf("Racing"))
    }

    @Test fun aDeletedProfilesCopyGoes() {
        save("Racing", 200)
        save("Other", 201)
        ControllerMappings.deleteProfile("Racing")
        onAnotherPhone()
        assertEquals(listOf("Other"), ControllerMappings.listProfiles())
        assertEquals(1, files().size)
    }

    @Test fun aFileThatIsNotAProfileIsLeftAlone() {
        val others = mapOf(
            "slip.pad.json" to "{\"name\": \"Mine\", \"values\": {",
            "empty.pad.json" to "{}",
            "nothing.pad.json" to "{\"name\": \"Nothing\"}",
            "other.touch.json" to JSONObject().put("name", "Touch").toString(),
        )
        folder.mkdirs()
        others.forEach { (name, text) -> File(folder, name).writeText(text) }
        save("Racing", 200)
        assertEquals(others, others.mapValues { (name, _) -> File(folder, name).takeIf { it.isFile }?.readText() })
        assertEquals(listOf("Racing"), ControllerMappings.listProfiles())
    }
}
