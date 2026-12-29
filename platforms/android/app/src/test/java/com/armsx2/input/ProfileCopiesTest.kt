// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** What happens to the files in the folder of profile copies, with the text "name=contents" for a profile. */
class ProfileCopiesTest {
    @get:Rule val root = TemporaryFolder()

    private val copies = ProfileCopies(".pro", { text -> text.split("=").let { if (it.size == 2) it[0] to it[1] else null } }) {
        name, contents -> "$name=$contents"
    }

    private fun put(file: String, text: String) = File(root.root, file).writeText(text)
    private fun texts() = root.root.listFiles()!!.filter { it.isFile && it.name.endsWith(".pro") }.map { it.readText() }.sorted()
    private fun ownFile() = root.root.list()!!.single()
    private fun keep(profiles: Map<String, String>) = copies.update(root.root, profiles) { profiles + it }

    @Test fun aFileThatComesDuringAChangeStays() {
        copies.update(root.root, mapOf("Race" to "a")) {
            put("friend.pro", "Friend=b")
            mapOf("Race" to "a")
        }
        assertEquals(listOf("Friend=b", "Race=a"), texts())
    }

    @Test fun aFileUnderTheNameOfACopyThatComesDuringAChangeStays() {
        keep(mapOf("Race" to "a"))
        val own = ownFile()
        File(root.root, own).delete()
        copies.update(root.root, mapOf("Race" to "a")) {
            put(own, "Race=b")
            mapOf("Race" to "a")
        }
        assertEquals(listOf("Race=a", "Race=b"), texts())
        assertEquals("Race=b", File(root.root, own).readText())
    }

    @Test fun whenNoFileCanBeWrittenNoneIsWrittenOverOrDeleted() {
        keep(mapOf("Race" to "a"))
        put(ownFile(), "Race=b")
        put("friend.pro", "Friend=c")
        // The place where a new text is made whole is taken.
        File(root.root, "profile.pro.part").mkdir()
        keep(mapOf("Race" to "a"))
        assertEquals(listOf("Friend=c", "Race=b"), texts())
    }

    @Test fun whatAFileHeldIsInAnotherOneBeforeItIsWrittenOver() {
        keep(mapOf("Race" to "a"))
        val own = File(root.root, ownFile())
        own.writeText("Race=b")
        copies.update(root.root, mapOf("Race" to "a")) { others ->
            // A folder with something in it, which no file can take the place of: the writing ends here.
            own.delete()
            File(own, "in it").mkdirs()
            mapOf("Race" to "a") + others
        }
        assertEquals(listOf("Race (2)=b"), texts())
    }

    @Test fun aNameWithANumberBelongsToTheFileThatHasIt() {
        put("1.pro", "Race=b")
        put("2.pro", "Race (2)=c")
        put("3.pro", "Race=d")
        assertEquals(mapOf("Race (2)" to "c", "Race (3)" to "b", "Race (4)" to "d"), copies.others(root.root, mapOf("Race" to "a")))
    }

    @Test fun aFileWithTheContentsOfAProfileOfItsNameIsNotAnotherOne() {
        put("1.pro", "Race=b")
        assertEquals(emptyMap<String, String>(), copies.others(root.root, mapOf("Race" to "a", "Race (2)" to "b")))
        // Under a name of its own it is one, whatever it holds.
        put("1.pro", "Friend=a")
        assertEquals(mapOf("Friend" to "a"), copies.others(root.root, mapOf("Race" to "a")))
    }

    @Test fun withoutAFolderTheChangeIsMade() {
        var given: Map<String, String>? = null
        copies.update(null, mapOf("Race" to "a")) { others -> others.also { given = it } }
        assertEquals(emptyMap<String, String>(), given)
    }
}
