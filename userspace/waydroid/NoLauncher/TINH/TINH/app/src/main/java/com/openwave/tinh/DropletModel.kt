package com.openwave.tinh

import kotlin.math.abs
import kotlin.math.floor

interface DropletScheduler {
    fun post(delay: Long, task: Runnable)
    fun cancel(task: Runnable)
}

interface DropletListener {
    fun typed(text: String)
    fun erase()
    fun enter()
    fun swipedDown()
    fun changed()
}

class DropletModel(
    private val scheduler: DropletScheduler,
    private val listener: DropletListener,
    private val clock: () -> Long
) {
    private data class Touch(val id: String, val x: Float, val y: Float, val done: Boolean)

    var width = DropletKeys.DESIGN_WIDTH
        set(value) {
            if (field == value) return
            field = value
            rebuild()
        }
    var page = "abc"
        private set(value) {
            field = value
            rebuild()
        }
    var keys = DropletKeys.keys(page, width)
        private set
    var shift = 0
        private set
    var holding = false
        private set
    var selection = 0
        private set
    var popupKey = ""
        private set
    var switching = false
        private set
    var reduceMotion = false
    private var numeric = false
    private var holdPoint = NO_POINT
    private var deletePoint = NO_POINT
    private var lastShiftTap = Long.MIN_VALUE / 2
    private var nextPage = "abc"
    private val active = LinkedHashMap<Int, Touch>()

    val popupShown get() = holdPoint != NO_POINT && popup != null
    val popup get() = DropletKeys.popup(key(popupKey), page, width, holding)

    private val holdTimer = Runnable {
        val key = key(popupKey)
        if (key != null && DropletKeys.alternates(key.ch, page).size > 1) {
            holding = true
            listener.changed()
        }
    }
    private val repeat = object : Runnable {
        override fun run() {
            listener.erase()
            scheduler.post(REPEAT_MS, this)
        }
    }
    private val layerSwitch = Runnable {
        switching = false
        page = nextPage
        listener.changed()
    }

    private fun rebuild() {
        keys = DropletKeys.keys(page, width)
    }

    fun key(id: String) = keys.firstOrNull { it.id == id }

    fun isPressed(id: String) = active.values.any { it.id == id }

    fun reset(numericField: Boolean) {
        numeric = numericField
        cancelAll()
        scheduler.cancel(layerSwitch)
        switching = false
        page = if (numeric) "num" else "abc"
        shift = 0
        listener.changed()
    }

    private fun emitText(ch: String) {
        listener.typed(DropletKeys.cased(ch, page, shift))
        if (shift == 1) shift = 0
    }

    private fun tapShift() {
        if (page != "abc") {
            switchLayer(if (page == "num") "sym" else "num")
            return
        }
        val now = clock()
        val twice = now - lastShiftTap < DOUBLE_TAP_MS
        lastShiftTap = now
        shift = if (twice) 2 else if (shift != 0) 0 else 1
    }

    private fun switchLayer(next: String) {
        nextPage = next
        scheduler.cancel(layerSwitch)
        if (reduceMotion) {
            layerSwitch.run()
        } else {
            switching = true
            scheduler.post(LAYER_MS, layerSwitch)
        }
    }

    private fun perform(key: Key) {
        when (key.type) {
            KeyType.CHAR -> emitText(key.ch)
            KeyType.SPACE -> listener.typed(" ")
            KeyType.SHIFT -> tapShift()
            KeyType.LAYER -> switchLayer(if (page == "abc") "num" else "abc")
            KeyType.ENTER -> listener.enter()
            KeyType.DELETE -> listener.erase()
        }
    }

    private fun commitPending() {
        for (point in active.keys.toList()) {
            val touch = active[point] ?: continue
            val key = key(touch.id) ?: continue
            if (touch.done || point == holdPoint && holding) continue
            if (key.type == KeyType.CHAR || key.type == KeyType.SPACE) {
                perform(key)
                active[point] = touch.copy(done = true)
            }
        }
    }

    fun press(point: Int, x: Float, y: Float) {
        val key = DropletKeys.keyAt(keys, x, y)
        if (key == null) {
            active[point] = Touch("", x, y, true)
            return
        }
        commitPending()
        active[point] = Touch(key.id, x, y, false)
        if (key.type == KeyType.CHAR && !key.plain) {
            holding = false
            selection = 0
            popupKey = key.id
            holdPoint = point
            scheduler.cancel(holdTimer)
            scheduler.post(HOLD_MS, holdTimer)
        }
        if (key.type == KeyType.DELETE) {
            deletePoint = point
            listener.erase()
            scheduler.cancel(repeat)
            scheduler.post(REPEAT_DELAY_MS, repeat)
        }
        listener.changed()
    }

    fun move(point: Int, x: Float, y: Float) {
        val touch = active[point] ?: return
        if (holding && point == holdPoint) {
            val shape = popup ?: return
            val index = floor((x - shape.first) / shape.cell).toInt().coerceIn(0, shape.choices.size - 1)
            if (index != selection) {
                selection = index
                listener.changed()
            }
            return
        }
        if (y - touch.y > SWIPE && y - touch.y > abs(x - touch.x)) {
            cancelAll()
            listener.changed()
            listener.swipedDown()
        }
    }

    fun release(point: Int) {
        val touch = active.remove(point) ?: return
        val key = key(touch.id)
        if (point == deletePoint) stopRepeat()
        if (key != null && !touch.done) {
            if (holding && point == holdPoint) {
                val choices = DropletKeys.alternates(key.ch, page)
                emitText(choices.getOrElse(selection) { key.ch })
            } else if (key.type != KeyType.DELETE) {
                perform(key)
            }
        }
        if (point == holdPoint) endPopup()
        listener.changed()
    }

    fun cancel(point: Int) {
        active.remove(point)
        if (point == deletePoint) stopRepeat()
        if (point == holdPoint) endPopup()
        listener.changed()
    }

    private fun endPopup() {
        scheduler.cancel(holdTimer)
        holding = false
        holdPoint = NO_POINT
    }

    private fun stopRepeat() {
        deletePoint = NO_POINT
        scheduler.cancel(repeat)
    }

    fun cancelAll() {
        active.clear()
        stopRepeat()
        scheduler.cancel(holdTimer)
        holding = false
        holdPoint = NO_POINT
        popupKey = ""
    }

    private companion object {
        const val NO_POINT = -1000
        const val HOLD_MS = 350L
        const val DOUBLE_TAP_MS = 350L
        const val REPEAT_DELAY_MS = 480L
        const val REPEAT_MS = 80L
        const val LAYER_MS = 70L
        const val SWIPE = 120f
    }
}
