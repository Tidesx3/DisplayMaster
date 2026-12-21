package com.displaymaster.client

import android.media.MediaCodecInfo

/**
 * The largest pictures this device's decoder for [codec] plays, as two boxes: one wide, one
 * upright. Every size that fits into one of them works. The PC sends a smaller picture when the
 * screen is bigger than that (a Galaxy Tab A7 has 2000x1200, its decoders stop at 1920x1088).
 * 0x0: no box for that orientation. Mirrors proto::DecodeLimit.
 */
data class DecodeLimit(val codec: Int, val landscapeW: Int, val landscapeH: Int, val portraitW: Int, val portraitH: Int)

/** What [decodeLimitOf] asks a decoder (MediaCodecInfo.VideoCapabilities; tests fake it). */
interface DecoderSizes {
    val maxWidth: Int
    val maxHeight: Int
    val widthAlignment: Int
    val heightAlignment: Int
    /** The tallest picture at this width; null if the width isn't supported at all. */
    fun maxHeightFor(width: Int): Int?
    fun maxWidthFor(height: Int): Int?
    fun supports(width: Int, height: Int): Boolean
}

fun decodeLimitOf(codec: Int, d: DecoderSizes): DecodeLimit {
    // Wide: as wide as the decoder goes, then as tall as it allows at that width.
    val wideW = alignDown(d.maxWidth, d.widthAlignment)
    val wide = box(wideW, d.maxHeightFor(wideW) ?: 0, d, shrinkWidth = false)
    // Upright: as tall as it goes, then as wide as it allows. Decoders that can't turn their
    // limit around get the same box as wide.
    val uprightH = alignDown(d.maxHeight, d.heightAlignment)
    val upright = box(d.maxWidthFor(uprightH) ?: 0, uprightH, d, shrinkWidth = true)
    return DecodeLimit(codec, wide.first, wide.second, upright.first, upright.second)
}

/** The corner (w, h), made smaller one alignment step at a time until the decoder agrees. */
private fun box(w: Int, h: Int, d: DecoderSizes, shrinkWidth: Boolean): Pair<Int, Int> {
    var bw = alignDown(w, d.widthAlignment)
    var bh = alignDown(h, d.heightAlignment)
    repeat(64) {
        if (bw <= 0 || bh <= 0) return 0 to 0
        if (d.supports(bw, bh)) return bw.coerceAtMost(MAX_SIDE) to bh.coerceAtMost(MAX_SIDE)
        if (shrinkWidth) bw -= d.widthAlignment.coerceAtLeast(1) else bh -= d.heightAlignment.coerceAtLeast(1)
    }
    return 0 to 0  // no agreement nearby: better unknown than wrong
}

private fun alignDown(v: Int, alignment: Int) = if (alignment > 1) v / alignment * alignment else v

private const val MAX_SIDE = 65535  // u16 on the wire

/** The real thing. */
class CapabilitySizes(private val caps: MediaCodecInfo.VideoCapabilities) : DecoderSizes {
    override val maxWidth: Int get() = caps.supportedWidths.upper
    override val maxHeight: Int get() = caps.supportedHeights.upper
    override val widthAlignment: Int get() = caps.widthAlignment
    override val heightAlignment: Int get() = caps.heightAlignment
    override fun maxHeightFor(width: Int): Int? = runCatching { caps.getSupportedHeightsFor(width).upper }.getOrNull()
    override fun maxWidthFor(height: Int): Int? = runCatching { caps.getSupportedWidthsFor(height).upper }.getOrNull()
    override fun supports(width: Int, height: Int): Boolean = runCatching { caps.isSizeSupported(width, height) }.getOrDefault(false)
}
