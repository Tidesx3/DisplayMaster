package com.displaymaster.client

import android.content.pm.PackageInstaller
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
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

    @Test fun sayingNoIsNotAnError() {
        assertNull(updateProblemOf(PackageInstaller.STATUS_FAILURE_ABORTED, "INSTALL_FAILED_ABORTED: User rejected permissions"))
        assertNull(updateProblemOf(PackageInstaller.STATUS_FAILURE_ABORTED, ""))
    }

    @Test fun androidsAnswersHaveTheirOwnText() {
        assertEquals(UpdateProblem.Blocked, updateProblemOf(PackageInstaller.STATUS_FAILURE_ABORTED, "INSTALL_FAILED_VERIFICATION_FAILURE"))
        assertEquals(UpdateProblem.Blocked, updateProblemOf(PackageInstaller.STATUS_FAILURE_BLOCKED, ""))
        assertEquals(UpdateProblem.Storage, updateProblemOf(PackageInstaller.STATUS_FAILURE_STORAGE, "INSTALL_FAILED_INSUFFICIENT_STORAGE"))
        assertEquals(UpdateProblem.OtherKey, updateProblemOf(PackageInstaller.STATUS_FAILURE_CONFLICT, "INSTALL_FAILED_UPDATE_INCOMPATIBLE: ..."))
        assertEquals(UpdateProblem.OtherKey, updateProblemOf(PackageInstaller.STATUS_FAILURE, "INSTALL_FAILED_UPDATE_INCOMPATIBLE: ..."))
        assertEquals(UpdateProblem.Other, updateProblemOf(PackageInstaller.STATUS_FAILURE_INVALID, "INSTALL_PARSE_FAILED_NOT_APK"))
        for (p in UpdateProblem.entries) assertNotEquals(p.name, 0, p.tips)
    }
}
