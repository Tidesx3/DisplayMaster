package com.displaymaster.client

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DecodeLimitsTest {
    /**
     * A decoder judged the way MediaCodecInfo.VideoCapabilities does: width and height ranges,
     * a block count, alignment, and with [swap] a long side and a short side instead.
     */
    private class FakeDecoder(
        val maxW: Int,
        val maxH: Int,
        val maxBlocks: Int = Int.MAX_VALUE,
        val swap: Boolean = false,
        val align: Int = 2,
    ) : DecoderSizes {
        override val maxWidth get() = if (swap) maxOf(maxW, maxH) else maxW
        override val maxHeight get() = if (swap) maxOf(maxW, maxH) else maxH
        override val widthAlignment get() = align
        override val heightAlignment get() = align
        override fun supports(width: Int, height: Int): Boolean {
            if (width <= 0 || height <= 0 || width % align != 0 || height % align != 0) return false
            val sizeOk = if (swap) maxOf(width, height) <= maxOf(maxW, maxH) && minOf(width, height) <= minOf(maxW, maxH)
            else width <= maxW && height <= maxH
            return sizeOk && ((width + 15) / 16).toLong() * ((height + 15) / 16) <= maxBlocks
        }
        override fun maxHeightFor(width: Int) = (maxHeight downTo 1).firstOrNull { supports(width, it) }
        override fun maxWidthFor(height: Int) = (maxWidth downTo 1).firstOrNull { supports(it, height) }
    }

    @Test
    fun snapdragon662StopsAt1920x1088InBothOrientations() {
        // Qualcomm's list for this chip: size 1920x1088, 8160 blocks, no turning around.
        val l = decodeLimitOf(Proto.CODEC_H264, FakeDecoder(1920, 1088, maxBlocks = 8160))
        assertEquals(DecodeLimit(Proto.CODEC_H264, 1920, 1088, 1920, 1088), l)
    }

    @Test
    fun aDecoderThatTurnsItsLimitAroundGetsAnUprightBox() {
        val l = decodeLimitOf(Proto.CODEC_HEVC, FakeDecoder(1920, 1088, swap = true))
        assertEquals(DecodeLimit(Proto.CODEC_HEVC, 1920, 1088, 1088, 1920), l)
    }

    @Test
    fun aBlockLimitMakesTheBoxShorter() {
        // 4096 wide and tall, but only as many blocks as 4096x2304 has.
        val l = decodeLimitOf(Proto.CODEC_HEVC, FakeDecoder(4096, 4096, maxBlocks = 256 * 144))
        assertEquals(4096, l.landscapeW)
        assertEquals(2304, l.landscapeH)
        assertEquals(2304, l.portraitW)
        assertEquals(4096, l.portraitH)
    }

    @Test
    fun boxesAreSizesTheDecoderAccepts() {
        for (d in listOf(FakeDecoder(1920, 1088, 8160), FakeDecoder(1920, 1080, align = 16), FakeDecoder(3840, 2160, 32400, swap = true))) {
            val l = decodeLimitOf(Proto.CODEC_H264, d)
            assertTrue(d.supports(l.landscapeW, l.landscapeH))
            assertTrue(d.supports(l.portraitW, l.portraitH))
        }
    }

    @Test
    fun aDecoderThatAgreesToNothingHasNoBox() {
        val nothing = object : DecoderSizes {
            override val maxWidth = 1920
            override val maxHeight = 1080
            override val widthAlignment = 2
            override val heightAlignment = 2
            override fun maxHeightFor(width: Int): Int? = null
            override fun maxWidthFor(height: Int): Int? = 1920
            override fun supports(width: Int, height: Int) = false
        }
        assertEquals(DecodeLimit(Proto.CODEC_AV1, 0, 0, 0, 0), decodeLimitOf(Proto.CODEC_AV1, nothing))
    }

    @Test
    fun theNoticeIsForPicturesMadeSmallerForTheDecoderOnly() {
        fun config(w: Int, h: Int, fullW: Int = 0, fullH: Int = 0) =
            VideoConfig(Proto.CODEC_H264, w, h, 60, 20000, 0f, 0f, 1f, 1f, DisplayMode.Extend, fullW, fullH)
        assertTrue(config(1812, 1088, 2000, 1200).smallerForDecoder)
        assertFalse(config(2000, 1200).smallerForDecoder)                // full size
        assertFalse(config(1500, 900).smallerForDecoder)                 // the PC's Resolution setting, or an older PC
        assertFalse(config(2000, 1200, 2000, 1200).smallerForDecoder)
        // Each situation is closed on its own: upright is another one.
        assertEquals(config(1812, 1088, 2000, 1200).sizeNoticeKey, config(1812, 1088, 2000, 1200).sizeNoticeKey)
        assertTrue(config(1812, 1088, 2000, 1200).sizeNoticeKey != config(652, 1088, 1200, 2000).sizeNoticeKey)
    }
}
