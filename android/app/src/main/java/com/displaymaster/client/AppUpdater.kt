package com.displaymaster.client

import android.app.Activity
import android.app.Application
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import androidx.core.net.toUri
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * A newer version of this app, offered by the PC. [checking]: asking the PC if it's there.
 * [problem]: the technical reason why the last try failed, null if it didn't.
 */
data class AppUpdate(val version: String, val checking: Boolean = false, val problem: String? = null)

/**
 * Below 0: [a] is older than [b]. Numbers, not text: 0.7.10 is newer than 0.7.9. Test builds come
 * before the release they lead up to: 0.7.1, 0.7.2-test1, 0.7.2-test2, 0.7.2.
 */
fun compareVersions(a: String, b: String): Int {
    fun parts(s: String): List<Int> {
        val numbers = s.substringBefore('-').split('.').map { it.toIntOrNull() ?: 0 }
        val test = s.substringAfter("-test", "").toIntOrNull() ?: Int.MAX_VALUE
        return List(3) { numbers.getOrElse(it) { 0 } } + test
    }
    return parts(a).zip(parts(b), Int::compareTo).firstOrNull { it != 0 } ?: 0
}

/**
 * Where the PC at [address] hands out [version] of this app. The version is in the link because
 * some browsers name the file after the link and ignore the name the PC sends. PCs that are newer
 * than this app know these links (from 0.7.2 on); they send older ones on to their own version.
 */
fun updateUrl(address: String, port: Int, version: String): String {
    val host = if (':' in address) "[$address]" else address
    val file = if (version.matches(Regex("[0-9A-Za-z.-]+"))) "DisplayMaster-$version.apk" else "DisplayMaster.apk"
    return "http://$host:$port/$file"
}

/**
 * Offers the PC's version of this app when it's newer: the PC says which one it has when the app
 * connects over Wi-Fi, and hands it out over HTTP (windows/host/src/transport/apk_server.h), the
 * same address as in the QR code on its Connection page. The browser downloads and installs it.
 *
 * Don't let the app install the update itself: Google Play Protect blocked test builds that could
 * do that as harmful (REQUEST_INSTALL_PACKAGES, 2026-12-19).
 */
class AppUpdater(app: Application, private val scope: CoroutineScope) {
    private val prefs = app.getSharedPreferences("update", Context.MODE_PRIVATE)
    private val installed = app.packageManager.getPackageInfo(app.packageName, 0).versionName.orEmpty()
    private val _state = MutableStateFlow<AppUpdate?>(null)
    val state: StateFlow<AppUpdate?> = _state.asStateFlow()

    init {
        val version = prefs.getString(VERSION, null)
        if (version != null && compareVersions(version, installed) > 0) {
            _state.value = AppUpdate(version)
        } else if (version != null) {
            NativeClient.nativeLog("update: now at version $installed")
            prefs.edit().clear().apply()
        }
    }

    /** The PC at [address] has [version] of this app. Called on any thread. */
    fun offer(version: String, address: String, port: Int) {
        if (compareVersions(version, installed) <= 0) return
        NativeClient.nativeLog("update: the PC has version $version, this app is $installed")
        prefs.edit().putString(VERSION, version).putString(URL_KEY, updateUrl(address, port, version)).apply()
        _state.value = AppUpdate(version)
    }

    /** The user tapped Update. Asks the PC first: a browser only says that a page can't be reached. */
    fun update(activity: Activity) {
        val version = _state.value?.version ?: return
        val url = prefs.getString(URL_KEY, "").orEmpty()
        _state.value = AppUpdate(version, checking = true)
        scope.launch {
            var problem = withContext(Dispatchers.IO) { problemWith(url) }
            if (problem == null) {
                try {
                    activity.startActivity(Intent(Intent.ACTION_VIEW, url.toUri()))
                } catch (e: ActivityNotFoundException) {
                    problem = "no browser"
                }
            }
            NativeClient.nativeLog("update: " + (problem?.let { "version $version failed, $it" } ?: "version $version opened in the browser"))
            _state.value = AppUpdate(version, problem = problem)
        }
    }

    /** Null: the PC has the file. */
    private fun problemWith(url: String): String? = try {
        val connection = URL(url).openConnection() as HttpURLConnection
        try {
            connection.requestMethod = "HEAD"
            connection.connectTimeout = 5000
            connection.readTimeout = 5000
            connection.useCaches = false
            if (connection.responseCode == 200) null else "the PC answered ${connection.responseCode}"
        } finally {
            connection.disconnect()
        }
    } catch (e: IOException) {
        // Java's messages name the PC's address. This ends up in public reports.
        val host = runCatching { URL(url).host }.getOrDefault("")
        val text = e.message.orEmpty().let { if (host.isEmpty()) it else it.replace(host, "(address)") }
        "${e.javaClass.simpleName}: ${IssueReport.withoutAddresses(text)}"
    }

    private companion object {
        const val VERSION = "version"
        const val URL_KEY = "url"
    }
}
