package com.displaymaster.client

import java.net.URLDecoder
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ProblemTest {
    /** Every text client.cpp and the PC's session.cpp / host.cpp can end a connection with. */
    private val messages = mapOf(
        "" to Problem.ConnectionLost,
        "Can't reach 192.168.1.20:47800 - is DisplayMaster running on the PC?" to Problem.CantReach,
        "Can't resolve living-room-pc" to Problem.CantResolve,
        "The PC didn't answer - update DisplayMaster on the PC" to Problem.PcOutdated,
        "The PC closed the connection - update DisplayMaster on the PC" to Problem.PcOutdated,
        "Secure connection to the PC failed" to Problem.Secure,
        "The PC closed the connection" to Problem.PcClosed,
        "Data from the PC failed verification" to Problem.BadData,
        "Corrupt data from the PC" to Problem.BadData,
        "Unexpected reply from the PC" to Problem.BadData,
        "This device can't decode the video format" to Problem.Decode,
        "Pairing cancelled" to Problem.PairingCancelled,
        "Not approved on the PC" to Problem.NotApproved,
        "Disconnected from the PC" to Problem.Kicked,
        "Update the DisplayMaster app on this device to connect over Wi-Fi" to Problem.AppOutdated,
        "Protocol version mismatch - update the app on both devices" to Problem.Version,
        "Could not start video: no video encoder on this PC (no NVENC)" to Problem.NoEncoder,
        "Could not start video on this PC - see host log" to Problem.NoVideo,
    )

    @Test fun everyMessageHasItsOwnText() {
        for ((message, problem) in messages) assertEquals(message, problem, problemOf(message, usb = false))
        assertEquals(Problem.CantReachUsb, problemOf("Can't reach 127.0.0.1:47800 - is ...", usb = true))
        assertEquals(Problem.Unknown, problemOf("Something new from a newer PC", usb = false))
    }

    @Test fun everythingExceptTheUsersOwnChoiceHasTips() {
        val choices = setOf(Problem.PairingCancelled, Problem.Kicked)
        for (p in Problem.entries) if (p in choices) assertEquals(0, p.tips) else assertNotEquals(p.name, 0, p.tips)
    }

    @Test fun addressIsShownButNeverReported() {
        assertEquals("192.168.1.20:47800", addressIn("Can't reach 192.168.1.20:47800 - is DisplayMaster running on the PC?"))
        assertEquals("living-room-pc", addressIn("Can't resolve living-room-pc"))
        for (message in messages.keys + "Lost 10.0.0.7:47800 somehow") {
            val url = URLDecoder.decode(IssueReport.url(message, false, "1.2.3", "Google Pixel 9, Android 16", "12:00:00.000 lost 10.0.0.7:47800"), "UTF-8")
            for (secret in listOf("192.168", "10.0.0.7", "living-room-pc")) assertFalse(message, secret in url)
        }
    }

    @Test fun longLogKeepsItsEndAndTheLinkStaysShort() {
        val log = (1..60).joinToString("\n") { "12:00:00.000 line $it " + "x()% ".repeat(60) }
        val url = IssueReport.url("Can't reach 192.168.1.20:47800 - is ...", false, "1.2.3", "Google Pixel 9, Android 16", log)
        assertTrue("${url.length}", url.length < 8000)  // GitHub answers longer ones with an error page
        assertTrue("line 60 " in URLDecoder.decode(url, "UTF-8"))
        assertFalse("line 1 " in URLDecoder.decode(url, "UTF-8"))
        assertEquals("(empty)", IssueReport.publicLog(""))
    }

    @Test fun reportFillsTheForm() {
        val url = IssueReport.url("This device can't decode the video format", true, "1.2.3", "samsung SM-F966B, Android 16",
            "12:00:00.000 decoder broke: dequeueInputBuffer failed (-10000)\n")
        assertTrue(url.startsWith("https://github.com/Tidesx3/DisplayMaster/issues/new?template=bug_report.yml&"))
        val fields = url.substringAfter('?').split('&').associate { it.substringBefore('=') to URLDecoder.decode(it.substringAfter('='), "UTF-8") }
        assertEquals("This device can't decode the video format", fields["title"])
        assertEquals("1.2.3 (Android app)", fields["version"])
        assertEquals("samsung SM-F966B, Android 16", fields["device"])
        assertTrue("(USB):\n> This device can't decode the video format\n" in fields.getValue("what-happened"))
        assertTrue("\n```\n12:00:00.000 decoder broke: dequeueInputBuffer failed (-10000)\n```" in fields.getValue("logs"))
        // The keys must be ids in the issue form, otherwise GitHub ignores them.
        val form = java.io.File("../../.github/ISSUE_TEMPLATE/bug_report.yml").readText()
        for (id in fields.keys - setOf("template", "title")) assertTrue(id, Regex("""(?m)^\s+id: $id\s*$""").containsMatchIn(form))
    }
}
