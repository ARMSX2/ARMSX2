package com.armsx2

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class GpuInfoRecommendationTest {
    @Before fun noReleaseListWasRead() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
    }

    // The driver settings page recommends our Turnip on every Adreno 6xx and 7xx and on the 8xx parts its device table
    // lists (810, 825, 829, 830, 840, 845, 850), the range the first-run setup offers it on (CustomDriver.isArmsx2TurnipPart), so a
    // player is told the same thing in both places.
    @Test
    fun ourTurnipIsRecommendedOnAdreno6xx7xxAndTheListed8xx() {
        for (r in listOf(
            "Adreno (TM) 610", "Adreno (TM) 618", "Adreno (TM) 650", "Adreno (TM) 660", "Adreno (TM) 690",
            "Adreno (TM) 702", "Adreno (TM) 730", "Adreno (TM) 740", "Adreno (TM) 750",
            "Adreno (TM) 810", "Adreno (TM) 825", "Adreno (TM) 829", "Adreno (TM) 830", "Adreno (TM) 840",
            "Adreno (TM) 845", "Adreno (TM) 850",
        )) {
            assertEquals(r, "ARMSX2 Turnip", GpuInfo.recommendation(r)?.sourceLabel)
            assertTrue(r, CustomDriver.isArmsx2TurnipPart(r))
        }
    }

    // The Anbernic RG 55G1's Adreno 613, which Qualcomm's GL driver names by its marketing name.
    @Test
    fun theAdrenoA12IsRecommendedOurTurnipAsTheAdreno613() {
        assertEquals("ARMSX2 Turnip", GpuInfo.recommendation("Adreno (TM) A12")?.sourceLabel)
    }

    // Marketing names nobody has identified on a device are not guessed at.
    @Test
    fun anUnlistedMarketingNameStaysOnTheGeneralPack() {
        assertEquals("KIMCHI", GpuInfo.recommendation("Adreno (TM) A32")?.sourceLabel)
    }

    // Every number from 800 up that our Turnip has no table row for keeps the StevenMXZ recommendation it had:
    // the 8xx parts the table lacks (on those our pack finds no device), and the 9xx and four-digit numbers the
    // same rule always caught.
    @Test
    fun otherNumbersFrom800UpStayOnStevenMXZsGen8Turnip() {
        for (r in listOf(
            "Adreno (TM) 812", "Adreno (TM) 820", "Adreno (TM) 855",
            "Adreno (TM) 900", "Adreno (TM) 8300", "Adreno (TM) 8500", "Adreno (TM) 6500",
        )) {
            assertEquals(r, "StevenMXZ · Adreno-Tools", GpuInfo.recommendation(r)?.sourceLabel)
            assertFalse(r, CustomDriver.isArmsx2TurnipPart(r))
        }
    }

    @Test
    fun olderAdrenoStaysOnTheGeneralPack() {
        assertEquals("KIMCHI", GpuInfo.recommendation("Adreno (TM) 540")?.sourceLabel)
        assertEquals("KIMCHI", GpuInfo.recommendation("Adreno (TM) 506")?.sourceLabel)
    }

    // Mali parts malisx2 lists for get malisx2 — the same predicate the download list uses, so the
    // card above the list never says "system" while the only listed driver is ours.
    @Test
    fun supportedMaliIsRecommendedMaliSX2() {
        for (r in listOf(
            "Mali-G57 MC2", "Mali-G78AE MC20", "Mali-G310 MC1", "Mali-G510 MC2", "Mali-G610 MC4", "Mali-G710 MC10",
            "Mali-G615 MC6", "Mali-G715-Immortalis MC11", "Mali-G31 MP2", "Mali-G51 MP4", "Mali-G52 MC2", "Mali-G76 MC4",
        ))
            assertEquals(r, "ARMSX2 · MaliSX2", GpuInfo.recommendation(r)?.sourceLabel)
    }

    /** The driver list as it is with the malisx2 [releases], newest first, read on the GPU [renderer]. */
    private fun readList(renderer: String, vararg releases: String) = CustomDriver.parseReleases(
        CustomDriver.MALISX2_SOURCE, renderer,
        releases.joinToString(",", "[", "]") { """{"tag_name":"v$it","assets":[{"name":"m.zip","browser_download_url":"https://example.com/$it.zip"}]}""" },
    )

    // malisx2 0.8.0 is the first one for the G720, G725 and G925. Until it is out the list has nothing to download there.
    @Test
    fun aFifthGenMaliIsRecommendedMaliSX2OnceThereIsAReleaseForIt() {
        for (r in listOf("Mali-G720 MC7", "Mali-G720-Immortalis MC12", "Mali-G725 MC6", "Mali-G925-Immortalis MC12")) {
            assertNull(r, GpuInfo.recommendation(r))
            readList(r, "0.7.3", "0.7.2")
            assertNull(r, GpuInfo.recommendation(r))
            readList(r, "0.8.0", "0.7.3")
            assertEquals(r, "ARMSX2 · MaliSX2", GpuInfo.recommendation(r)?.sourceLabel)
            // It stays known when the list is empty the next time.
            readList(r)
            assertEquals(r, "ARMSX2 · MaliSX2", GpuInfo.recommendation(r)?.sourceLabel)
            noReleaseListWasRead()
        }
    }

    @Test
    fun otherGpusGetNoRecommendation() {
        for (r in listOf(
            null, "", "Mali", "Mali-G71 MP20", "Mali-G72 MP12", "Mali-G620 MC4", "Mali-G625 MC2", "Mali-T880 MP12",
            "PowerVR B-Series BXM-8-256", "Xclipse 940",
        ))
            assertNull(r.toString(), GpuInfo.recommendation(r))
    }
}
