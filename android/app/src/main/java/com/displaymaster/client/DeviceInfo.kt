package com.displaymaster.client

import android.app.Activity
import android.content.Context
import android.content.pm.PackageManager
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.os.Build
import android.provider.Settings
import android.view.InputDevice
import androidx.window.layout.WindowMetricsCalculator
import java.util.UUID
import kotlin.math.roundToInt

/** Everything the host needs to know about this device, gathered for the Hello message. */
object DeviceInfo {
    data class Geometry(
        val width: Int,
        val height: Int,
        val dpi: Int,
        val refreshMhz: Int,
        val rotation: Int,
        val posture: Int,
    )

    data class Hello(
        val deviceId: String,
        val name: String,
        val model: String,
        val sdk: Int,
        val geometry: Geometry,
        val codecMask: Int,
        val inputCaps: Int,
        val transport: Int,
        val appVersion: String,
        val decodeLimits: List<DecodeLimit> = emptyList(),
    )

    fun hello(activity: Activity, transport: Int, posture: Int): Hello {
        val decoders = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.filter { !it.isEncoder }
        return Hello(
            deviceId = deviceId(activity),
            name = deviceName(activity),
            model = "${Build.MANUFACTURER} ${Build.MODEL}",
            sdk = Build.VERSION.SDK_INT,
            geometry = geometry(activity, posture),
            codecMask = decodableCodecs(decoders),
            inputCaps = inputCaps(activity),
            transport = transport,
            appVersion = appVersion(activity),
            decodeLimits = decodeLimits(decoders),
        )
    }

    fun appVersion(context: Context): String =
        context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()

    /** Full window size in physical pixels (the stream activity runs edge-to-edge, fullscreen). */
    fun geometry(activity: Activity, posture: Int): Geometry {
        val bounds = WindowMetricsCalculator.getOrCreate().computeCurrentWindowMetrics(activity).bounds
        @Suppress("DEPRECATION")
        val display = if (Build.VERSION.SDK_INT >= 30) activity.display else activity.windowManager.defaultDisplay
        // Highest refresh rate the panel offers at its current resolution (e.g. 120 Hz).
        val refresh = display?.supportedModes
            ?.filter { it.physicalWidth == display.mode.physicalWidth && it.physicalHeight == display.mode.physicalHeight }
            ?.maxOfOrNull { it.refreshRate } ?: display?.refreshRate ?: 60f
        return Geometry(
            width = bounds.width(),
            height = bounds.height(),
            dpi = activity.resources.displayMetrics.densityDpi,
            refreshMhz = (refresh * 1000).roundToInt(),
            rotation = display?.rotation ?: 0,
            posture = posture,
        )
    }

    private val MIMES = listOf(
        "video/avc" to Proto.CODEC_H264,
        "video/hevc" to Proto.CODEC_HEVC,
        "video/av01" to Proto.CODEC_AV1,
    )

    private fun MediaCodecInfo.plays(mime: String) = supportedTypes.any { it.equals(mime, ignoreCase = true) }

    /** Hardware decoders only: software decoding can't keep up with a 120 Hz desktop. */
    fun decodableCodecs(decoders: List<MediaCodecInfo>): Int {
        var mask = 0
        fun hw(info: MediaCodecInfo): Boolean =
            if (Build.VERSION.SDK_INT >= 29) info.isHardwareAccelerated
            else !info.name.startsWith("OMX.google.") && !info.name.startsWith("c2.android.")
        for ((mime, codec) in MIMES) {
            if (decoders.any { info -> hw(info) && info.plays(mime) }) {
                mask = mask or Proto.codecBit(codec)
            }
        }
        // H.264 is always decodable, even if only in software.
        return mask or Proto.codecBit(Proto.CODEC_H264)
    }

    /**
     * How big a picture each decoder plays. Asks the decoder the native client will get: the
     * first one in the list for that format (AMediaCodec_createDecoderByType picks it).
     */
    fun decodeLimits(decoders: List<MediaCodecInfo>): List<DecodeLimit> = MIMES.mapNotNull { (mime, codec) ->
        val info = decoders.firstOrNull { it.plays(mime) } ?: return@mapNotNull null
        val caps = runCatching { info.getCapabilitiesForType(mime).videoCapabilities }.getOrNull() ?: return@mapNotNull null
        decodeLimitOf(codec, CapabilitySizes(caps)).takeIf { it.landscapeW > 0 || it.portraitW > 0 }
    }

    fun inputCaps(context: Context): Int {
        var caps = Proto.CAP_TOUCH or Proto.CAP_KEYBOARD
        val hasStylus = InputDevice.getDeviceIds().any { id ->
            InputDevice.getDevice(id)?.supportsSource(InputDevice.SOURCE_STYLUS) == true
        } || context.packageManager.hasSystemFeature("com.sec.feature.spen_usp")
        if (hasStylus) {
            caps = caps or Proto.CAP_PEN or Proto.CAP_PEN_TILT or Proto.CAP_PEN_HOVER or Proto.CAP_PEN_ERASER
        }
        return caps
    }

    fun deviceName(context: Context): String =
        Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME)
            ?: "${Build.MANUFACTURER} ${Build.MODEL}"

    private fun deviceId(context: Context): String {
        val prefs = context.getSharedPreferences("device", Context.MODE_PRIVATE)
        return prefs.getString("id", null) ?: UUID.randomUUID().toString().also {
            prefs.edit().putString("id", it).apply()
        }
    }

    fun isTouchscreen(context: Context) = context.packageManager.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN)
}
