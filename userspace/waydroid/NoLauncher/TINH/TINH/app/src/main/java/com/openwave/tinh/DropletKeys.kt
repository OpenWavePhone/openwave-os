package com.openwave.tinh

import kotlin.math.max
import kotlin.math.min

enum class KeyType { CHAR, SHIFT, DELETE, LAYER, SPACE, ENTER }

data class Box(val x: Float, val y: Float, val width: Float, val height: Float) {
    val centerX get() = x + width / 2
    val centerY get() = y + height / 2

    fun contains(px: Float, py: Float) = px >= x && px < x + width && py >= y && py < y + height
}

data class Key(
    val id: String,
    val type: KeyType,
    val hit: Box,
    val face: Box,
    val ch: String = "",
    val label: String = "",
    val size: Float = 40f,
    val plain: Boolean = false
)

data class Popup(
    val ch: String,
    val choices: List<String>,
    val cell: Float,
    val x0: Float,
    val x1: Float,
    val y0: Float,
    val y1: Float,
    val y2: Float,
    val cx: Float,
    val cy: Float,
    val first: Float
) {
    val multiple get() = choices.size > 1
}

object DropletKeys {
    const val DESIGN_WIDTH = 768f
    const val HEIGHT = 524f
    const val MAX_AREA = 1100f
    const val HEADROOM = 112f
    const val SCREEN_HEIGHT = 1296f

    private val accents = mapOf(
        "s" to "sßşșśš", "a" to "aàáâäåæ", "e" to "eéèêëę", "i" to "iıíîïì", "o" to "oöóôõø",
        "u" to "uüúûùū", "c" to "cçćč", "g" to "gğ", "n" to "nñńň", "z" to "zžźż", "y" to "yýÿ",
        "l" to "lł", "r" to "rřŕ", "t" to "tťþ", "d" to "dďð"
    )

    fun rows(page: String): List<String> = when (page) {
        "num" -> listOf("1234567890", "@#\$_&-+()", "*\"':;!?")
        "sym" -> listOf("~`|•√π÷×{}", "€£¥^°=[]<", "%©®™>\\/")
        else -> listOf("qwertyuiop", "asdfghjkl", "zxcvbnm")
    }

    fun unit(screenWidth: Int, screenHeight: Int) =
        max(0.25f, min(screenWidth / DESIGN_WIDTH, screenHeight / SCREEN_HEIGHT))

    fun areaWidth(width: Float) = min(width, MAX_AREA)

    fun stretch(width: Float) = areaWidth(width) / DESIGN_WIDTH

    fun areaX(width: Float) = (width - areaWidth(width)) / 2

    fun keys(page: String, width: Float): List<Key> {
        val k = stretch(width)
        val ox = areaX(width)
        val list = mutableListOf<Key>()
        fun add(id: String, type: KeyType, hit: FloatArray, face: FloatArray, ch: String = "",
                label: String = "", size: Float = 40f, plain: Boolean = false) {
            list.add(Key(
                id, type,
                Box(ox + hit[0] * k, hit[1], hit[2] * k, hit[3]),
                Box(ox + face[0] * k, face[1], face[2] * k, face[3]),
                ch, label, size, plain
            ))
        }
        val starts = floatArrayOf(0f, 38.4f, 115.2f)
        val tops = floatArrayOf(16f, 148f, 276f)
        rows(page).forEachIndexed { r, characters ->
            characters.forEachIndexed { i, character ->
                val x = starts[r] + i * 76.8f
                add("char:$character", KeyType.CHAR, floatArrayOf(x, tops[r], 76.8f, 124f),
                    floatArrayOf(x, tops[r] + 20, 76.8f, 80f), ch = character.toString(), size = 48f)
            }
        }
        add("shift", KeyType.SHIFT, floatArrayOf(8f, 276f, 106f, 124f), floatArrayOf(24f, 296f, 90f, 74f),
            label = when (page) { "abc" -> "shift"; "num" -> "=\\<"; else -> "?123" })
        add("delete", KeyType.DELETE, floatArrayOf(656f, 276f, 108f, 124f), floatArrayOf(674f, 306f, 72f, 52f))
        add("layer", KeyType.LAYER, floatArrayOf(4f, 404f, 180f, 120f), floatArrayOf(16f, 414f, 156f, 96f),
            label = if (page == "abc") "123?!," else "ABC", size = 48f)
        add("comma", KeyType.CHAR, floatArrayOf(184f, 404f, 76f, 120f), floatArrayOf(184f, 414f, 76f, 96f),
            ch = ",", plain = true)
        add("space", KeyType.SPACE, floatArrayOf(260f, 404f, 250f, 120f), floatArrayOf(268f, 414f, 234f, 96f),
            label = "EN")
        add("period", KeyType.CHAR, floatArrayOf(510f, 404f, 76f, 120f), floatArrayOf(510f, 414f, 76f, 96f),
            ch = ".", plain = true)
        add("enter", KeyType.ENTER, floatArrayOf(586f, 404f, 182f, 120f), floatArrayOf(594f, 414f, 158f, 96f))
        return list
    }

    fun keyAt(keys: List<Key>, x: Float, y: Float) = keys.firstOrNull { it.hit.contains(x, y) }

    fun cased(ch: String, page: String, shift: Int): String {
        if (page != "abc" || shift == 0) return ch
        return when (ch) {
            "i" -> "I"
            "ß" -> "ẞ"
            else -> ch.uppercase(java.util.Locale.ROOT)
        }
    }

    fun alternates(ch: String, page: String): List<String> {
        val text = if (page == "abc") accents[ch] ?: ch else ch
        return text.map { it.toString() }
    }

    fun popup(key: Key?, page: String, width: Float, expanded: Boolean): Popup? {
        if (key == null || key.type != KeyType.CHAR || key.plain) return null
        val choices = if (expanded) alternates(key.ch, page) else listOf(key.ch)
        val multiple = choices.size > 1
        val cell = if (multiple) 50f else 80f
        val boxWidth = choices.size * cell + if (multiple) 8f else 0f
        val cx = key.hit.centerX
        val cy = key.hit.y + 60
        val x0 = max(4f, min(width - 4 - boxWidth, if (multiple) cx - 80 else cx - boxWidth / 2))
        val y0 = cy - 182
        val y1 = y0 + if (multiple) 118f else 108f
        return Popup(key.ch, choices, cell, x0, x0 + boxWidth, y0, y1, cy + 44, cx, cy,
            x0 + if (multiple) 4f else 0f)
    }
}
