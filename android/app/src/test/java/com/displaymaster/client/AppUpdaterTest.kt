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
}
