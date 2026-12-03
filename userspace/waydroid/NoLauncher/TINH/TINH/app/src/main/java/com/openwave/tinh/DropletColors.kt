package com.openwave.tinh

import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt

data class DropletPalette(val base: Int, val key: Int, val strong: Int)

object DropletColors {
    const val DEFAULT_HUE = 0.58f
    const val DEFAULT_SATURATION = 0.7f

    fun parse(value: String?): Pair<Float, Float> {
        val parts = value?.split(',')?.map { it.toIntOrNull() }
        if (parts == null || parts.size != 2 || parts.any { it == null || it !in 0..1000 }) {
            return DEFAULT_HUE to DEFAULT_SATURATION
        }
        return parts[0]!! / 1000f to parts[1]!! / 1000f
    }

    fun hsl(hue: Float, saturation: Float, lightness: Float): Int {
        val chroma = (1 - abs(2 * lightness - 1)) * saturation.coerceIn(0f, 1f)
        val sector = (hue % 1f + 1f) % 1f * 6
        val second = chroma * (1 - abs(sector % 2 - 1))
        val (r, g, b) = when (sector.toInt()) {
            0 -> Triple(chroma, second, 0f)
            1 -> Triple(second, chroma, 0f)
            2 -> Triple(0f, chroma, second)
            3 -> Triple(0f, second, chroma)
            4 -> Triple(second, 0f, chroma)
            else -> Triple(chroma, 0f, second)
        }
        val m = lightness - chroma / 2
        fun channel(v: Float) = ((v + m) * 255).roundToInt().coerceIn(0, 255)
        return (0xff shl 24) or (channel(r) shl 16) or (channel(g) shl 8) or channel(b)
    }

    fun luminance(color: Int): Float {
        fun channel(shift: Int): Float {
            val v = (color shr shift and 0xff) / 255f
            return if (v <= 0.03928f) v / 12.92f else ((v + 0.055f) / 1.055f).pow(2.4f)
        }
        return 0.2126f * channel(16) + 0.7152f * channel(8) + 0.0722f * channel(0)
    }

    private fun shade(hue: Float, saturation: Float, lightness: Float, contrast: Float): Int {
        var light = lightness
        var color = hsl(hue, saturation, light)
        while (light > 0.05f && 1.05f / (luminance(color) + 0.05f) < contrast) {
            light -= 0.01f
            color = hsl(hue, saturation, light)
        }
        return color
    }

    fun palette(hue: Float, saturation: Float): DropletPalette {
        val scale = max(0f, min(1.2f, saturation / 0.7f))
        val base = max(0f, hue)
        return DropletPalette(
            shade(base, 0.49f * scale, 0.28f, 4.5f),
            shade(base, 0.40f * scale, 0.40f, 4.5f),
            shade(base, 0.37f * scale, 0.47f, 3f)
        )
    }
}
