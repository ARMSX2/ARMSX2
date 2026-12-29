package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/**
 * The driver list's malisx2 switch: which installed pack counts as malisx2, which one is the newest,
 * what the notices call it, and when the list offers the switch. The core decides the OSD notice
 * from the same facts (GSDriverReport::MaliSX2NoticeFor); the list offers the switch under the
 * same conditions, minus the open Vulkan device that only the core can read.
 */
class CustomDriverMaliSX2Test {
    private fun pack(id: String, name: String, lib: String) = CustomDriver.InstalledDriver(
        id = id, name = name, description = "", author = "", vendor = "", version = "",
        libraryName = lib, driverDir = File("/drivers/$id"),
    )

    private val malisx2_041 = pack("armsx2libmali-0.4.1", "malisx2 0.4.1 (g1a2b3c4)", "libvulkan_malisx2.so")
    private val malisx2_050 = pack("armsx2libmali-0.5.0", "malisx2 0.5.0 (g9f8e7d6)", "libvulkan_malisx2.so")
    private val malisx2_073 = pack("armsx2libmali-0.7.3", "malisx2 0.7.3 (308fe121c7)", "libvulkan_malisx2.so")
    private val malisx2_080 = pack("local-malisx2-0.8.0", "malisx2 0.8.0 (0a1b2c3d4e)", "libvulkan_malisx2.so")
    private val turnip = pack("armsx2turnip-26.1", "turnip 26.1", "libvulkan_freedreno.so")
    private val g57 = "Mali-G57 MC2"
    private val g720 = "Mali-G720 MC7"

    @Test
    fun malisx2PacksAreToldByIdOrLibraryInEitherSpelling() {
        assertTrue(CustomDriver.isMaliSX2Pack("armsx2libmali-0.4.1", "libvulkan_freedreno.so"))
        assertTrue(CustomDriver.isMaliSX2Pack("some-id", "libvulkan_malisx2.so"))
        assertTrue(CustomDriver.isMaliSX2Pack("ARMSX2LIBMALI-0.3.1", "x.so"))
        assertFalse(CustomDriver.isMaliSX2Pack("armsx2turnip-26.1", "libvulkan_freedreno.so"))
    }

    @Test
    fun theNewestInstalledMaliSX2PackWins() {
        assertEquals(malisx2_050, CustomDriver.installedMaliSX2(listOf(malisx2_041, turnip, malisx2_050), g57))
        assertEquals(malisx2_050, CustomDriver.installedMaliSX2(listOf(malisx2_050, malisx2_041), g57))
        assertNull(CustomDriver.installedMaliSX2(listOf(turnip), g57))
        assertNull(CustomDriver.installedMaliSX2(emptyList(), g57))
    }

    @Test
    fun theListLeadsWithOurNewestPack() {
        val malisx2_0100 = pack("local-malisx2-0.10.0", "malisx2 0.10.0 (g0a0b0c0)", "libvulkan_malisx2.so")
        val other = pack("local-a", "A driver 99", "libvulkan.so")
        assertEquals(
            listOf(malisx2_0100, malisx2_050, malisx2_041, other, turnip),
            CustomDriver.inListOrder(listOf(malisx2_041, other, malisx2_0100, turnip, malisx2_050)),
        )
        val old = pack("armsx2turnip-axfl3-010-turnip", "ARMSX2 Turnip axfl3-010", "libvulkan_freedreno.so")
        val new = pack("armsx2turnip-axfl3-012-turnip", "ARMSX2 Turnip axfl3-012", "libvulkan_freedreno.so")
        assertEquals(listOf(new, old, turnip), CustomDriver.inListOrder(listOf(turnip, old, new)))
    }

    @Test
    fun thePickerEndsWithTheSystemDriver() {
        val packs = listOf(malisx2_041, turnip, malisx2_050)
        assertEquals(listOf(malisx2_050.id, malisx2_041.id, turnip.id, ""), CustomDriver.pickerOrder(packs, null))
        // Following the global driver stays next to our newest pack, or leads when none is installed.
        assertEquals(listOf(malisx2_050.id, "inherit", malisx2_041.id, turnip.id, ""), CustomDriver.pickerOrder(packs, "inherit"))
        assertEquals(listOf("inherit", turnip.id, ""), CustomDriver.pickerOrder(listOf(turnip), "inherit"))
        assertEquals(listOf("inherit", ""), CustomDriver.pickerOrder(emptyList(), "inherit"))
        assertEquals(listOf(""), CustomDriver.pickerOrder(emptyList(), null))
    }

    @Test
    fun theLabelDropsTheBuildTag() {
        assertEquals("malisx2 0.4.1", CustomDriver.maliSX2Label(malisx2_041))
        assertEquals("plain", CustomDriver.maliSX2Label(pack("armsx2libmali-x", "plain", "libvulkan_malisx2.so")))
        // A name that is only a tag still gives a label.
        assertEquals("(tag)", CustomDriver.maliSX2Label(pack("armsx2libmali-x", "(tag)", "libvulkan_malisx2.so")))
    }

    // The RG 476H case: malisx2 installed, "System Vulkan driver" selected.
    @Test
    fun offersTheSwitchWhenMaliSX2IsInstalledAndTheSystemDriverRuns() {
        assertEquals(malisx2_041, CustomDriver.maliSX2SwitchOffer(g57, listOf(malisx2_041), null))
    }

    @Test
    fun offersTheSwitchWhenAnotherPackRuns() {
        assertEquals(malisx2_041, CustomDriver.maliSX2SwitchOffer(g57, listOf(malisx2_041, turnip), turnip.id))
    }

    @Test
    fun offersNothingWhenAMaliSX2PackIsAlreadySelected() {
        assertNull(CustomDriver.maliSX2SwitchOffer(g57, listOf(malisx2_041, malisx2_050), malisx2_041.id))
    }

    @Test
    fun offersNothingWhenNoMaliSX2PackIsInstalled() {
        assertNull(CustomDriver.maliSX2SwitchOffer(g57, listOf(turnip), null))
        assertNull(CustomDriver.maliSX2SwitchOffer(g57, emptyList(), null))
    }

    // malisx2 up to 0.5.0 finds no G720, and 0.5.1 to 0.7.3 let it write past the end of a table.
    @Test
    fun aPackTooOldForAG720CountsAsNotInstalledThere() {
        assertNull(CustomDriver.installedMaliSX2(listOf(malisx2_050, malisx2_073), g720))
        assertNull(CustomDriver.maliSX2SwitchOffer(g720, listOf(malisx2_073), null))
        assertEquals(malisx2_080, CustomDriver.installedMaliSX2(listOf(malisx2_073, malisx2_080), g720))
        assertEquals(malisx2_080, CustomDriver.maliSX2SwitchOffer(g720, listOf(malisx2_080), null))
        // A name that carries no release number says nothing about the GPUs it drives.
        assertTrue(CustomDriver.isMaliSX2TooOld("my driver", g720))
        assertFalse(CustomDriver.isMaliSX2TooOld("my driver", g57))
        assertFalse(CustomDriver.isMaliSX2TooOld("malisx2 0.4.1", g57))
    }

    @Test
    fun offersNothingOnAGpuTheListDoesNotOfferMaliSX2For() {
        assertNull(CustomDriver.maliSX2SwitchOffer("Adreno (TM) 650", listOf(malisx2_041), null))
        assertNull(CustomDriver.maliSX2SwitchOffer("Mali-T880", listOf(malisx2_041), null))
        assertNull(CustomDriver.maliSX2SwitchOffer("Mali-G620 MC4", listOf(malisx2_080), null))
        assertNull(CustomDriver.maliSX2SwitchOffer(null, listOf(malisx2_041), null))
    }
}
