package com.armsx2.update

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * JVM tests for the updater's version check: the latest release's tag against the installed
 * versionName, for a stable install and for a test build.
 */
class UpdateVersionTest {
    @Test
    fun aNewerReleaseIsOffered() {
        assertTrue(isNewer("3.0.3", "3.0.2"))
        assertTrue(isNewer("v3.0.4", "3.0.3"))
        assertTrue(isNewer("3.1", "3.0.9"))
        assertTrue(isNewer("3.0.10", "3.0.9"))
    }

    @Test
    fun theSameOrAnOlderReleaseIsNot() {
        assertFalse(isNewer("3.0.3", "3.0.3"))
        assertFalse(isNewer("3.0.2", "3.0.3"))
        assertFalse(isNewer("2.6.4.3.r", "2.6.4.3"))
    }

    @Test
    fun aTestBuildIsOfferedTheReleaseItLeadsUpTo() {
        assertTrue(isNewer("3.0.3", "3.0.3-test16"))
        assertTrue(isNewer("2.7.2", "2.7.2-arcade-test1"))
        assertTrue(isNewer("3.0.4", "3.0.3-test16"))
    }

    @Test
    fun aTestBuildIsNotOfferedAnOlderRelease() {
        assertFalse(isNewer("3.0.3", "3.0.4-test1"))
        assertFalse(isNewer("3.0.2", "3.0.3-test16"))
    }
}
