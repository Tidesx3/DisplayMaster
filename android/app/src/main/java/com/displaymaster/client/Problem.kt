package com.displaymaster.client

import androidx.annotation.ArrayRes
import androidx.annotation.StringRes
import java.net.URLEncoder

/**
 * A failed or ended connection as the user sees it: one plain sentence and, if there is something
 * to do, steps to try. The native client and the PC send their messages in English ([problemOf]).
 */
enum class Problem(
    @param:StringRes val text: Int,
    @param:ArrayRes val tips: Int = 0,  // 0: the user or the PC's user decided this, nothing to fix or report
) {
    ConnectionLost(R.string.connection_lost, R.array.tips_connection),
    CantReachUsb(R.string.err_cant_reach_usb, R.array.tips_usb),
    CantReach(R.string.err_cant_reach, R.array.tips_wifi),
    CantResolve(R.string.err_cant_resolve, R.array.tips_name),
    PcClosed(R.string.err_pc_closed, R.array.tips_connection),
    PcOutdated(R.string.err_pc_outdated, R.array.tips_pc_outdated),
    Secure(R.string.err_secure_failed, R.array.tips_data),
    BadData(R.string.err_bad_data, R.array.tips_data),
    Decode(R.string.err_decode, R.array.tips_decode),
    PairingCancelled(R.string.err_pairing_cancelled),
    NotApproved(R.string.err_not_approved, R.array.tips_not_approved),
    Kicked(R.string.err_kicked),
    AppOutdated(R.string.err_app_outdated, R.array.tips_app_outdated),
    Version(R.string.err_version, R.array.tips_version),
    NoEncoder(R.string.err_no_encoder, R.array.tips_no_encoder),
    NoVideo(R.string.err_no_video, R.array.tips_no_video),
    Unknown(R.string.err_unknown, R.array.tips_connection),
}

fun problemOf(message: String, usb: Boolean): Problem = when {
    message.isBlank() -> Problem.ConnectionLost
    message.startsWith("Can't reach ") -> if (usb) Problem.CantReachUsb else Problem.CantReach
    message.startsWith("Can't resolve ") -> Problem.CantResolve
    message.contains("update DisplayMaster on the PC") -> Problem.PcOutdated
    message == "The PC closed the connection" -> Problem.PcClosed
    message == "Secure connection to the PC failed" -> Problem.Secure
    message == "Data from the PC failed verification" -> Problem.BadData
    message == "Corrupt data from the PC" -> Problem.BadData
    message == "Unexpected reply from the PC" -> Problem.BadData
    message == "This device can't decode the video format" -> Problem.Decode
    message == "Pairing cancelled" -> Problem.PairingCancelled
    message == "Not approved on the PC" -> Problem.NotApproved
    message == "Disconnected from the PC" -> Problem.Kicked
    message.startsWith("Update the DisplayMaster app") -> Problem.AppOutdated
    message.startsWith("Protocol version mismatch") -> Problem.Version
    message.startsWith("Could not start video: no video encoder") -> Problem.NoEncoder
    message.startsWith("Could not start video") -> Problem.NoVideo
    else -> Problem.Unknown
}

/** The address or name in "Can't reach 192.168.1.20:47800 - is ..." / "Can't resolve my-pc". */
fun addressIn(message: String): String =
    message.removePrefix("Can't reach ").removePrefix("Can't resolve ").substringBefore(" - ")

/** A GitHub bug report with everything the app knows filled in. The user reads and submits it. */
object IssueReport {
    const val ISSUES = "https://github.com/Tidesx3/DisplayMaster/issues"

    /** [device]: model and Android version, never the name the user gave it. Issues are public. */
    fun url(message: String, usb: Boolean, appVersion: String, device: String, log: String): String {
        val error = publicText(message, usb)
        val fields = listOf(
            "template" to "bug_report.yml",  // the rest: field ids in .github/ISSUE_TEMPLATE/bug_report.yml
            "title" to error,
            "what-happened" to "The Android app showed this error (${if (usb) "USB" else "Wi-Fi"}):\n> $error\n\nWhat I was doing:\n",
            "version" to "$appVersion (Android app)",
            "device" to device,
            "logs" to "PC log, not attached yet: in DisplayMaster on the PC, open Settings > Export logs, then drag the file into this box.\n\n" +
                "App log:\n```\n${publicLog(log)}\n```",
        )
        return "$ISSUES/new?" + fields.joinToString("&") { (k, v) -> "$k=" + URLEncoder.encode(v, "UTF-8") }
    }

    /** The end of the app's log. Browsers and GitHub refuse very long links, so only as much as fits well. */
    internal fun publicLog(log: String): String {
        val lines = log.trim().lines().map { withoutAddresses(it) }
        var size = 0
        return lines.takeLastWhile { size += it.length + 1; size <= MAX_LOG }.joinToString("\n").ifBlank { "(empty)" }
    }

    private const val MAX_LOG = 2500
    internal fun withoutAddresses(s: String) = s.replace(Regex("""\d{1,3}(\.\d{1,3}){3}(:\d+)?"""), "(address)")

    /** The English message without the PC's address or name. */
    internal fun publicText(message: String, usb: Boolean): String = when (problemOf(message, usb)) {
        Problem.ConnectionLost -> "Connection lost"
        Problem.CantReachUsb, Problem.CantReach -> "Can't reach the PC"
        Problem.CantResolve -> "Can't find the PC by its name"
        else -> withoutAddresses(message).take(300)
    }
}
