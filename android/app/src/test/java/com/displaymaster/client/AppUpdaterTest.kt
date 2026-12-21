package com.displaymaster.client

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AppUpdaterTest {
    @Test fun versionsCompareAsNumbers() {
        assertTrue(compareVersions("0.7.10", "0.7.9") > 0)
        assertTrue(compareVersions("0.8.0", "0.7.99") > 0)
        assertTrue(compareVersions("0.7.2", "0.7.3") < 0)
        assertEquals(0, compareVersions("0.7.3", "0.7.3"))
        assertEquals(0, compareVersions("0.8", "0.8.0"))
        assertTrue(compareVersions("0.7.4", "") > 0)
    }

    @Test fun testBuildsComeBeforeTheirRelease() {
        val order = listOf("0.7.1", "0.7.2-test1", "0.7.2-test2", "0.7.2-test10", "0.7.2", "0.7.10", "0.8.0-test1", "0.8.0")
        order.zipWithNext { a, b ->
            assertTrue("$a, $b", compareVersions(a, b) < 0)
            assertTrue("$b, $a", compareVersions(b, a) > 0)
        }
        assertEquals(0, compareVersions("0.7.2-test2", "0.7.2-test2"))
    }

    @Test fun theUpdateLinkNamesTheVersion() {
        assertEquals("http://192.168.0.101:47800/DisplayMaster-0.7.2.apk", updateUrl("192.168.0.101", 47800, "0.7.2"))
        assertEquals("http://[fe80::1]:47800/DisplayMaster-0.7.2-test4.apk", updateUrl("fe80::1", 47800, "0.7.2-test4"))
        // Not a version: the old link, which the PC sends on to its own version.
        assertEquals("http://10.0.0.2:47800/DisplayMaster.apk", updateUrl("10.0.0.2", 47800, "0.7/../x?y"))
        assertEquals("http://10.0.0.2:47800/DisplayMaster.apk", updateUrl("10.0.0.2", 47800, ""))
    }
}
