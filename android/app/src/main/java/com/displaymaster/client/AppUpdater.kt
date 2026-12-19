package com.displaymaster.client

import android.app.Activity
import android.app.Application
import android.app.PendingIntent
import android.content.ActivityNotFoundException
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInfo
import android.content.pm.PackageInstaller
import android.os.Build
import android.provider.Settings
import androidx.annotation.ArrayRes
import androidx.annotation.StringRes
import androidx.core.content.IntentCompat
import androidx.core.content.pm.PackageInfoCompat
import androidx.core.net.toUri
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

enum class UpdateStep { Available, Downloading, Ready, Installing, Failed }

/** A newer version of this app, offered by the PC. [message]: the technical reason for [problem]. */
data class AppUpdate(
    val version: String,
    val step: UpdateStep,
    val progress: Float = 0f,
    val problem: UpdateProblem = UpdateProblem.Other,
    val message: String = "",
)

/** Why an update failed, as the user sees it. */
enum class UpdateProblem(@param:StringRes val text: Int, @param:ArrayRes val tips: Int) {
    Download(R.string.update_err_download, R.array.tips_update_download),
    Storage(R.string.update_err_storage, R.array.tips_update_storage),
    Blocked(R.string.update_err_blocked, R.array.tips_update_blocked),
    OtherKey(R.string.update_err_key, R.array.tips_update_key),
    Other(R.string.update_err_other, R.array.tips_update_other),
}

/** Below 0: [a] is older than [b]. Numbers, not text: 0.7.10 is newer than 0.7.9. */
fun compareVersions(a: String, b: String): Int {
    fun parts(s: String) = s.split('.').map { it.toIntOrNull() ?: 0 }
    val x = parts(a)
    val y = parts(b)
    return (0 until maxOf(x.size, y.size)).map { (x.getOrElse(it) { 0 }).compareTo(y.getOrElse(it) { 0 }) }.firstOrNull { it != 0 } ?: 0
}

/** What Android's answer to an installation means. Null: the user said no, which isn't an error. */
fun updateProblemOf(status: Int, message: String): UpdateProblem? = when (status) {
    PackageInstaller.STATUS_FAILURE_ABORTED ->
        if (message.isBlank() || "INSTALL_FAILED_ABORTED" in message) null else UpdateProblem.Blocked
    PackageInstaller.STATUS_FAILURE_BLOCKED -> UpdateProblem.Blocked
    PackageInstaller.STATUS_FAILURE_STORAGE -> UpdateProblem.Storage
    PackageInstaller.STATUS_FAILURE_CONFLICT -> UpdateProblem.OtherKey
    else -> if ("UPDATE_INCOMPATIBLE" in message) UpdateProblem.OtherKey else UpdateProblem.Other
}

/**
 * Keeps this app at the PC's version without a cable: the PC says which version it has when the app
 * connects over Wi-Fi, and hands it out over HTTP (windows/host/src/transport/apk_server.h). Android
 * only accepts an update signed with the same key, so the download itself needs no protection.
 *
 * Updates download while connected and wait for a tap on the home screen. Never install them in the
 * background, though Android 12+ allows that: Google Play Protect asks the user about builds it
 * hasn't seen, and the question would pop up over whatever they're doing.
 */
class AppUpdater(
    private val app: Application,
    private val scope: CoroutineScope,
) {
    private val prefs = prefs(app)
    private val dir = File(app.cacheDir, "update")
    private val installed: PackageInfo = app.packageManager.getPackageInfo(app.packageName, 0)
    private val _state = MutableStateFlow<AppUpdate?>(null)
    val state: StateFlow<AppUpdate?> = _state.asStateFlow()
    private var job: Job? = null

    /** Android 8+: the user hasn't allowed this app to install apps yet. */
    fun needsPermission() = Build.VERSION.SDK_INT >= 26 && !app.packageManager.canRequestPackageInstalls()

    init {
        restore()
        scope.launch { results.collect { if (it != null) onResult(it) } }
    }

    /** An update that was found or downloaded earlier, or that failed while the app wasn't running. */
    private fun restore() {
        val version = prefs.getString(VERSION, null) ?: return
        if (compareVersions(version, installed.versionName.orEmpty()) <= 0) {
            NativeClient.nativeLog("update: now at version ${installed.versionName}")
            prefs.edit().clear().apply()
            scope.launch(Dispatchers.IO) { dir.deleteRecursively() }
            return
        }
        val failed = prefs.getString(FAILED, null)?.let { runCatching { UpdateProblem.valueOf(it) }.getOrDefault(UpdateProblem.Other) }
        _state.value = when {
            failed != null -> AppUpdate(version, UpdateStep.Failed, problem = failed, message = prefs.getString(MESSAGE, "").orEmpty())
            file(version).exists() -> AppUpdate(version, UpdateStep.Ready)
            else -> AppUpdate(version, UpdateStep.Available)
        }
    }

    /** The PC at [address] has [version] of this app. Called on any thread. */
    fun offer(version: String, address: String, port: Int) {
        // The version becomes part of a file name: nothing but numbers and dots.
        if (!VERSION_FORMAT.matches(version) || compareVersions(version, installed.versionName.orEmpty()) <= 0) return
        scope.launch {
            val host = if (':' in address) "[$address]" else address
            if (version != prefs.getString(VERSION, null)) {
                NativeClient.nativeLog("update: the PC has version $version, this app is ${installed.versionName}")
                job?.cancel()
                prefs.edit().clear().putString(VERSION, version).apply()
                _state.value = AppUpdate(version, UpdateStep.Available)
            }
            prefs.edit().putString(URL_KEY, "http://$host:$port/DisplayMaster.apk").apply()
            // A failed download (not kept in FAILED) is worth another try, a refused installation isn't.
            _state.update { if (it?.step == UpdateStep.Failed && FAILED !in prefs) AppUpdate(version, UpdateStep.Available) else it }
            if (_state.value?.step == UpdateStep.Available && job?.isActive != true) {
                job = launch {
                    delay(SETTLE_MS)  // the stream starts first
                    download(version, gently = true)
                }
            }
        }
    }

    /** The user tapped Update. */
    fun update(activity: Activity) {
        val update = _state.value ?: return
        val version = update.version
        // A file that couldn't be installed may be damaged: fetch it again. Not if the device only refused it.
        if (update.step == UpdateStep.Failed && update.problem != UpdateProblem.Blocked) file(version).delete()
        prefs.edit().remove(FAILED).remove(MESSAGE).apply()
        if (!needsPermission()) return start(version)
        // Android 11 ends the app when the user changes this setting, so remember to go on.
        prefs.edit().putBoolean(GO_ON, true).apply()
        try {
            activity.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, "package:${app.packageName}".toUri()))
        } catch (e: ActivityNotFoundException) {
            prefs.edit().remove(GO_ON).apply()
            fail(version, UpdateProblem.Blocked, "no settings page for installing apps")
        }
    }

    /** Back from the settings page: go on if the user allowed it. */
    fun onResume() {
        if (!prefs.getBoolean(GO_ON, false)) return
        prefs.edit().remove(GO_ON).apply()
        val version = _state.value?.version ?: return
        if (needsPermission()) NativeClient.nativeLog("update: not allowed to install apps") else start(version)
    }

    private fun start(version: String) {
        val old = job
        job = scope.launch {
            old?.cancelAndJoin()
            if (file(version).exists() || download(version, gently = false)) install(version)
        }
    }

    // --- download

    private fun file(version: String) = File(dir, "$version.apk")

    /** [gently]: in the background while streaming, so leave the Wi-Fi to the video and keep quiet about errors. */
    private suspend fun download(version: String, gently: Boolean): Boolean {
        _state.value = AppUpdate(version, UpdateStep.Downloading)
        try {
            withContext(Dispatchers.IO) { fetch(version, gently) }
            NativeClient.nativeLog("update: version $version downloaded")
            _state.value = AppUpdate(version, UpdateStep.Ready)
            return true
        } catch (e: CancellationException) {
            _state.update { if (it?.step == UpdateStep.Downloading) AppUpdate(version, UpdateStep.Available) else it }
            throw e
        } catch (e: NotAnUpdateException) {
            fail(version, UpdateProblem.Other, e.message.orEmpty())
        } catch (e: IOException) {
            val full = app.cacheDir.usableSpace < MIN_SPACE
            // Java's messages name the PC's address. This ends up in public reports.
            val host = runCatching { URL(prefs.getString(URL_KEY, "")).host }.getOrDefault("")
            val text = e.message.orEmpty().let { if (host.isEmpty()) it else it.replace(host, "(address)") }
            val reason = "${e.javaClass.simpleName}: ${IssueReport.withoutAddresses(text)}"
            if (gently) {
                NativeClient.nativeLog("update: download failed, trying again at the next connection ($reason)")
                _state.value = AppUpdate(version, UpdateStep.Available)
            } else {
                fail(version, if (full) UpdateProblem.Storage else UpdateProblem.Download, "download failed ($reason)", remember = false)
            }
        }
        return false
    }

    private suspend fun fetch(version: String, gently: Boolean) {
        dir.deleteRecursively()
        if (!dir.mkdirs()) throw IOException("no folder for the download")
        val part = File(dir, "$version.part")
        val connection = URL(prefs.getString(URL_KEY, "")).openConnection() as HttpURLConnection
        try {
            connection.connectTimeout = 5000
            connection.readTimeout = 10000
            connection.instanceFollowRedirects = false
            connection.useCaches = false
            if (connection.responseCode != 200) throw IOException("the PC answered ${connection.responseCode}")
            val size = connection.contentLength
            if (size !in 1..MAX_SIZE) throw IOException("unexpected size $size")
            var done = 0
            connection.inputStream.use { input ->
                part.outputStream().use { output ->
                    val buffer = ByteArray(64 * 1024)
                    while (true) {
                        val n = input.read(buffer)
                        if (n < 0) break
                        done += n
                        if (done > size) throw IOException("more data than announced")
                        output.write(buffer, 0, n)
                        _state.value = AppUpdate(version, UpdateStep.Downloading, done.toFloat() / size)
                        currentCoroutineContext().ensureActive()
                        if (gently) delay(n * 1000L / GENTLE_BYTES_PER_S)
                    }
                }
            }
            if (done != size) throw IOException("ended after $done of $size bytes")
        } finally {
            connection.disconnect()
        }
        val info = app.packageManager.getPackageArchiveInfo(part.path, 0) ?: throw IOException("the file is damaged")
        if (info.packageName != app.packageName || PackageInfoCompat.getLongVersionCode(info) <= PackageInfoCompat.getLongVersionCode(installed)) {
            throw NotAnUpdateException("the PC sent ${info.packageName} ${info.versionName}, not version $version")
        }
        if (!part.renameTo(file(version))) throw IOException("couldn't save the file")
    }

    private class NotAnUpdateException(message: String) : IOException(message)

    // --- installation

    private suspend fun install(version: String) {
        _state.value = AppUpdate(version, UpdateStep.Installing)
        NativeClient.nativeLog("update: installing version $version")
        try {
            withContext(Dispatchers.IO) { commit(file(version), version) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {  // IOException, SecurityException (device policy), IllegalStateException (too many sessions)
            val full = app.cacheDir.usableSpace < MIN_SPACE
            val problem = if (full) UpdateProblem.Storage else if (e is SecurityException) UpdateProblem.Blocked else UpdateProblem.Other
            fail(version, problem, "${e.javaClass.simpleName}: ${e.message.orEmpty()}")
        }
    }

    private fun commit(apk: File, version: String) {
        val installer = app.packageManager.packageInstaller
        for (old in installer.mySessions) runCatching { installer.abandonSession(old.sessionId) }
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        params.setAppPackageName(app.packageName)
        params.setSize(apk.length())
        if (Build.VERSION.SDK_INT >= 31) params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED)
        val id = installer.createSession(params)
        installer.openSession(id).use { session ->
            session.openWrite("DisplayMaster.apk", 0, apk.length()).use { output ->
                apk.inputStream().use { it.copyTo(output) }
                session.fsync(output)
            }
            val answer = Intent(app, InstallReceiver::class.java).putExtra(VERSION, version)
            // Mutable: Android adds the result to it.
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
            session.commit(PendingIntent.getBroadcast(app, id, answer, flags).intentSender)
        }
    }

    private fun fail(version: String, problem: UpdateProblem, message: String, remember: Boolean = true) {
        NativeClient.nativeLog("update: version $version failed, $message")
        if (remember) prefs.edit().putString(FAILED, problem.name).putString(MESSAGE, message).apply()
        _state.value = AppUpdate(version, UpdateStep.Failed, problem = problem, message = message)
    }

    private fun onResult(result: Result) {
        results.value = null
        if (_state.value?.version != result.version) return
        _state.value = when {
            result.problem != null -> AppUpdate(result.version, UpdateStep.Failed, problem = result.problem, message = result.message)
            file(result.version).exists() -> AppUpdate(result.version, UpdateStep.Ready)
            else -> AppUpdate(result.version, UpdateStep.Available)
        }
    }

    private data class Result(val version: String, val problem: UpdateProblem?, val message: String)

    /** Android's answer to [commit]. After a successful update there's no app left to tell. */
    class InstallReceiver : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            val version = intent.getStringExtra(VERSION) ?: return
            val status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)
            val message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE).orEmpty()
            when (status) {
                PackageInstaller.STATUS_SUCCESS -> return
                PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                    val confirm = IntentCompat.getParcelableExtra(intent, Intent.EXTRA_INTENT, Intent::class.java)
                    NativeClient.nativeLog("update: Android wants the user to confirm version $version")
                    if (confirm != null) context.startActivity(confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                    results.value = Result(version, null, "")  // the button stays, in case the dialog gets lost
                }
                else -> {
                    NativeClient.nativeLog("update: version $version not installed, status $status $message")
                    val problem = updateProblemOf(status, message)
                    if (problem != null) {
                        // The app may not be running any more: kept for the next start.
                        prefs(context).edit().putString(FAILED, problem.name).putString(MESSAGE, "status $status $message").apply()
                    }
                    results.value = Result(version, problem, "status $status $message")
                }
            }
        }
    }

    private companion object {
        const val VERSION = "version"
        const val URL_KEY = "url"
        const val FAILED = "failed"    // UpdateProblem of the last try, shown until the user tries again
        const val MESSAGE = "message"
        const val GO_ON = "goOn"       // the user is on the settings page that allows installing
        val VERSION_FORMAT = Regex("""\d{1,6}(\.\d{1,6}){1,3}""")
        const val SETTLE_MS = 10_000L
        const val GENTLE_BYTES_PER_S = 1_000_000
        const val MAX_SIZE = 200_000_000
        const val MIN_SPACE = 50_000_000L

        val results = MutableStateFlow<Result?>(null)
        fun prefs(context: Context) = context.getSharedPreferences("update", Context.MODE_PRIVATE)!!
    }
}
