package com.openwave.tinh

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DropletTest {
    private class Rig : DropletScheduler, DropletListener {
        var now = 1000L
        private val pending = mutableListOf<Pair<Long, Runnable>>()
        val text = StringBuilder()
        var erased = 0
        var entered = 0
        var swiped = 0
        val model = DropletModel(this, this) { now }

        override fun post(delay: Long, task: Runnable) {
            pending.add(now + delay to task)
        }

        override fun cancel(task: Runnable) {
            pending.removeAll { it.second === task }
        }

        fun advance(delay: Long) {
            val end = now + delay
            while (true) {
                val next = pending.filter { it.first <= end }.minByOrNull { it.first } ?: break
                pending.remove(next)
                now = next.first
                next.second.run()
            }
            now = end
        }

        override fun typed(text: String) {
            this.text.append(text)
        }

        override fun erase() {
            erased++
        }

        override fun enter() {
            entered++
        }

        override fun swipedDown() {
            swiped++
        }

        override fun changed() {}

        fun key(id: String) = model.key(id)!!.hit

        fun tap(id: String) {
            val box = key(id)
            model.press(0, box.centerX, box.centerY)
            model.release(0)
            advance(70)
        }
    }

    @Test
    fun layoutMatchesTheNativeKeyboard() {
        val keys = DropletKeys.keys("abc", 768f)
        fun center(id: String) = keys.first { it.id == id }.hit.centerX
        assertEquals(38.4f, center("char:q"), 0.1f)
        assertEquals(76.8f, center("char:a"), 0.1f)
        assertEquals(153.6f, center("char:z"), 0.1f)
        assertEquals("space", DropletKeys.keyAt(keys, 380f, 464f)!!.id)
        assertEquals("enter", DropletKeys.keyAt(keys, 670f, 464f)!!.id)
        assertEquals("shift", DropletKeys.keyAt(keys, 60f, 338f)!!.id)
    }

    @Test
    fun typesAndActs() {
        val rig = Rig()
        for (id in listOf("char:h", "char:i", "space", "comma", "period", "delete", "enter")) rig.tap(id)
        assertEquals("hi ,.", rig.text.toString())
        assertEquals(1, rig.erased)
        assertEquals(1, rig.entered)
    }

    @Test
    fun shiftOnceThenLock() {
        val rig = Rig()
        rig.tap("shift")
        rig.tap("char:d")
        rig.tap("char:e")
        rig.advance(400)
        rig.tap("shift")
        rig.tap("shift")
        assertEquals(2, rig.model.shift)
        rig.tap("char:o")
        rig.tap("char:k")
        rig.advance(400)
        rig.tap("shift")
        assertEquals(0, rig.model.shift)
        assertEquals("DeOK", rig.text.toString())
    }

    @Test
    fun symbolPages() {
        val rig = Rig()
        rig.tap("layer")
        assertEquals("num", rig.model.page)
        rig.tap("char:3")
        rig.tap("shift")
        assertEquals("sym", rig.model.page)
        rig.tap("char:€")
        rig.tap("layer")
        assertEquals("abc", rig.model.page)
        assertEquals("3€", rig.text.toString())
    }

    @Test
    fun holdSlidesToAnAccent() {
        val rig = Rig()
        val box = rig.key("char:s")
        rig.model.press(0, box.centerX, box.centerY)
        rig.advance(360)
        assertTrue(rig.model.holding)
        val popup = rig.model.popup!!
        assertEquals("sßşșśš", popup.choices.joinToString(""))
        rig.model.move(0, popup.first + 2.5f * popup.cell, box.centerY - 100)
        assertEquals(2, rig.model.selection)
        rig.model.release(0)
        assertEquals("ş", rig.text.toString())
    }

    @Test
    fun popupStaysOnScreenAndInsideTheHeadroom() {
        val keys = DropletKeys.keys("abc", 768f)
        for (id in listOf("char:a", "char:p", "char:l", "char:q")) {
            val popup = DropletKeys.popup(keys.first { it.id == id }, "abc", 768f, true)!!
            assertTrue(id, popup.x0 >= 4)
            assertTrue(id, popup.x1 <= 764)
            assertTrue(id, popup.y0 >= -DropletKeys.HEADROOM)
        }
        assertNull(DropletKeys.popup(keys.first { it.id == "comma" }, "abc", 768f, true))
    }

    @Test
    fun fastTypingKeepsOrder() {
        val rig = Rig()
        val q = rig.key("char:q")
        val w = rig.key("char:w")
        rig.model.press(1, q.centerX, q.centerY)
        rig.model.press(2, w.centerX, w.centerY)
        rig.model.release(1)
        rig.model.release(2)
        assertEquals("qw", rig.text.toString())
    }

    @Test
    fun deleteRepeatsWhileHeld() {
        val rig = Rig()
        val box = rig.key("delete")
        rig.model.press(0, box.centerX, box.centerY)
        rig.advance(750)
        rig.model.release(0)
        assertEquals(5, rig.erased)
        rig.advance(300)
        assertEquals(5, rig.erased)
    }

    @Test
    fun swipeDownClosesWithoutTyping() {
        val rig = Rig()
        val box = rig.key("char:t")
        rig.model.press(0, box.centerX, box.centerY)
        rig.model.move(0, box.centerX, box.centerY + 80)
        rig.model.move(0, box.centerX, box.centerY + 200)
        rig.model.release(0)
        assertEquals(1, rig.swiped)
        assertEquals("", rig.text.toString())
    }

    @Test
    fun numericFieldOpensDigits() {
        val rig = Rig()
        rig.model.reset(true)
        assertEquals("num", rig.model.page)
        rig.model.reset(false)
        assertEquals("abc", rig.model.page)
    }

    @Test
    fun wideScreensKeepKeysCentred() {
        assertEquals(1100f, DropletKeys.areaWidth(1600f), 0.1f)
        assertEquals(250f, DropletKeys.areaX(1600f), 0.1f)
        val q = DropletKeys.keys("abc", 1600f).first { it.id == "char:q" }
        assertEquals(250f + 38.4f * 1100f / 768f, q.hit.centerX, 0.1f)
    }

    @Test
    fun sizeFollowsTheScreenLikeTheNativeKeyboard() {
        assertEquals(1f, DropletKeys.unit(768, 1298), 0.001f)
        assertEquals(1080f / 768f, DropletKeys.unit(1080, 2450), 0.001f)
        assertEquals(700f / 1296f, DropletKeys.unit(1366, 700), 0.001f)
    }

    @Test
    fun coloursFollowTheHue() {
        for (hue in listOf(0f, 0.15f, 0.33f, 0.5f, 0.58f, 0.77f)) {
            val palette = DropletColors.palette(hue, 0.7f)
            assertTrue(1.05f / (DropletColors.luminance(palette.base) + 0.05f) >= 4.5f)
            assertTrue(1.05f / (DropletColors.luminance(palette.key) + 0.05f) >= 4.5f)
        }
        val grey = DropletColors.palette(0.77f, 0f).base
        assertEquals(grey shr 16 and 0xff, grey and 0xff)
    }

    @Test
    fun onlyWellFormedColoursAreAccepted() {
        assertEquals(0.017f to 0.7f, DropletColors.parse("17,700"))
        val fallback = DropletColors.DEFAULT_HUE to DropletColors.DEFAULT_SATURATION
        for (value in listOf(null, "", "1", "a,b", "1001,5", "-1,5", "1,2,3")) {
            assertEquals(fallback, DropletColors.parse(value))
        }
    }
}
