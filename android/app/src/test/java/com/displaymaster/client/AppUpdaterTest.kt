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
}
