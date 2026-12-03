package com.openwave.tinh

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

class DropletView(context: Context, private val output: DropletListener) : View(context), DropletListener {
    private val queue = Handler(Looper.getMainLooper())
    val model = DropletModel(object : DropletScheduler {
        override fun post(delay: Long, task: Runnable) {
            queue.postDelayed(task, delay)
        }

        override fun cancel(task: Runnable) {
            queue.removeCallbacks(task)
        }
    }, this, SystemClock::uptimeMillis)

    var palette = DropletColors.palette(DropletColors.DEFAULT_HUE, DropletColors.DEFAULT_SATURATION)
        set(value) {
            field = value
            invalidate()
        }

    private var unit = 1f
    private var popupProgress = 0f
    private var popupTarget = 0f
    private var animator: ValueAnimator? = null
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.createFromAsset(context.assets, FONT)
        textAlign = Paint.Align.CENTER
    }

    val headroomPixels get() = (DropletKeys.HEADROOM * unit).roundToInt()

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val width = MeasureSpec.getSize(widthMeasureSpec)
        val screen = context.getSystemService(WindowManager::class.java).maximumWindowMetrics.bounds
        unit = DropletKeys.unit(screen.width(), screen.height())
        setMeasuredDimension(width, ((DropletKeys.HEIGHT + DropletKeys.HEADROOM) * unit).roundToInt())
        model.width = width / unit
    }

    override fun typed(text: String) = output.typed(text)
    override fun erase() = output.erase()
    override fun enter() = output.enter()
    override fun swipedDown() = output.swipedDown()

    override fun changed() {
        val target = if (model.popupShown) 1f else 0f
        if (target != popupTarget) {
            popupTarget = target
            animator?.cancel()
            if (ValueAnimator.areAnimatorsEnabled()) {
                animator = ValueAnimator.ofFloat(popupProgress, target).apply {
                    duration = if (target > 0) 60L else 120L
                    addUpdateListener {
                        popupProgress = it.animatedValue as Float
                        invalidate()
                    }
                    start()
                }
            } else {
                popupProgress = target
            }
        }
        invalidate()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        model.reduceMotion = !ValueAnimator.areAnimatorsEnabled()
        fun x(index: Int) = event.getX(index) / unit
        fun y(index: Int) = event.getY(index) / unit - DropletKeys.HEADROOM
        val index = event.actionIndex
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN ->
                model.press(event.getPointerId(index), x(index), y(index))
            MotionEvent.ACTION_MOVE ->
                for (i in 0 until event.pointerCount) model.move(event.getPointerId(i), x(i), y(i))
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> model.release(event.getPointerId(index))
            MotionEvent.ACTION_CANCEL ->
                for (i in 0 until event.pointerCount) model.cancel(event.getPointerId(i))
        }
        return true
    }

    override fun onDraw(canvas: Canvas) {
        canvas.save()
        canvas.scale(unit, unit)
        canvas.translate(0f, DropletKeys.HEADROOM)
        paint.shader = null
        paint.style = Paint.Style.FILL
        paint.color = palette.base
        canvas.drawRect(0f, 0f, model.width, DropletKeys.HEIGHT, paint)
        drawTicks(canvas)
        for (key in model.keys) drawKey(canvas, key)
        drawPopup(canvas)
        canvas.restore()
    }

    private fun drawTicks(canvas: Canvas) {
        val rows = DropletKeys.rows(model.page)
        val k = DropletKeys.stretch(model.width)
        val ox = DropletKeys.areaX(model.width)
        paint.color = WHITE
        TICKS.forEachIndexed { r, spec ->
            paint.shader = LinearGradient(0f, spec[1], 0f, spec[1] + 46, 0x00ffffff, 0x8cffffff.toInt(),
                Shader.TileMode.CLAMP)
            for (i in 0 until rows[r].length - 1) {
                val x = ox + (spec[0] + (i + 1) * 76.8f) * k
                canvas.drawRect(x, spec[1], x + 2, spec[1] + 46, paint)
            }
        }
        paint.shader = null
    }

    private fun drawLabel(canvas: Canvas, value: String, x: Float, y: Float, size: Float, color: Int) {
        text.textSize = size
        text.color = color
        val metrics = text.fontMetrics
        canvas.drawText(value, x, y - (metrics.ascent + metrics.descent) / 2, text)
    }

    private fun drawKey(canvas: Canvas, key: Key) {
        val face = key.face
        val down = model.isPressed(key.id)
        val shifted = key.type == KeyType.SHIFT && model.page == "abc" && model.shift > 0
        val fill = when {
            key.type == KeyType.CHAR -> null
            shifted -> WHITE
            key.type == KeyType.DELETE -> if (down) lighter(palette.strong) else palette.strong
            down -> palette.strong
            else -> palette.key
        }
        val rect = RectF(face.x, face.y, face.x + face.width, face.y + face.height)
        if (fill != null) {
            paint.color = fill
            val left = if (key.type == KeyType.DELETE) 26f else 8f
            val path = Path()
            path.addRoundRect(rect, floatArrayOf(left, left, 8f, 8f, 8f, 8f, left, left), Path.Direction.CW)
            canvas.drawPath(path, paint)
        }
        when (key.type) {
            KeyType.DELETE -> {
                paint.color = WHITE
                for (angle in floatArrayOf(45f, -45f)) {
                    canvas.save()
                    canvas.rotate(angle, face.centerX, face.centerY)
                    canvas.drawRect(face.centerX - 16, face.centerY - 1.5f, face.centerX + 16, face.centerY + 1.5f, paint)
                    canvas.restore()
                }
            }
            KeyType.ENTER -> {
                val left = face.centerX - 24
                val top = face.centerY - 24
                val arrow = Path().apply {
                    moveTo(left + 6, top + 42)
                    lineTo(left + 42, top + 6)
                    moveTo(left + 16, top + 6)
                    lineTo(left + 42, top + 6)
                    lineTo(left + 42, top + 32)
                }
                paint.color = WHITE
                paint.style = Paint.Style.STROKE
                paint.strokeWidth = 2f
                canvas.drawPath(arrow, paint)
                paint.style = Paint.Style.FILL
            }
            else -> {
                if (!(model.switching && key.type == KeyType.CHAR)) {
                    val value = if (key.type == KeyType.CHAR) DropletKeys.cased(key.ch, model.page, model.shift)
                        else key.label
                    drawLabel(canvas, value, face.centerX, face.centerY, key.size,
                        if (shifted) palette.base else WHITE)
                }
                if (shifted && model.shift == 2) {
                    paint.color = palette.base
                    val bottom = face.y + face.height - 10
                    canvas.drawRect(face.x + 20, bottom - 4, face.x + face.width - 20, bottom, paint)
                }
            }
        }
    }

    private fun drawPopup(canvas: Canvas) {
        if (popupProgress <= 0f) return
        val p = model.popup ?: return
        canvas.save()
        canvas.scale(0.35f + 0.65f * popupProgress, 0.2f + 0.8f * popupProgress, p.cx, p.cy)
        val layer = canvas.saveLayerAlpha(null, (255 * min(1f, popupProgress * 1.5f)).roundToInt())
        val left = max(p.x0, p.cx - 62)
        val right = min(p.x1, p.cx + 62)
        val path = Path().apply {
            moveTo(p.x0 + 10, p.y0)
            lineTo(p.x1 - 10, p.y0)
            quadTo(p.x1, p.y0, p.x1, p.y0 + 10)
            lineTo(p.x1, p.y1 - 10)
            quadTo(p.x1, p.y1, max(right, p.x1 - 10), p.y1)
            lineTo(right, p.y1)
            lineTo(p.cx + 38, p.y1 + 26)
            lineTo(p.cx + 38, p.y2)
            lineTo(p.cx - 38, p.y2)
            lineTo(p.cx - 38, p.y1 + 26)
            lineTo(left, p.y1)
            lineTo(min(left, p.x0 + 10), p.y1)
            quadTo(p.x0, p.y1, p.x0, p.y1 - 10)
            lineTo(p.x0, p.y0 + 10)
            quadTo(p.x0, p.y0, p.x0 + 10, p.y0)
            close()
        }
        paint.color = WHITE
        paint.shader = LinearGradient(0f, p.y1, 0f, p.y2,
            intArrayOf(palette.key, palette.key, palette.key and 0x00ffffff),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        paint.shader = null
        p.choices.forEachIndexed { index, choice ->
            val x = p.first + index * p.cell
            if (p.multiple && model.selection == index) {
                paint.color = palette.strong
                canvas.drawRoundRect(x, p.y0 + 18, x + p.cell, p.y0 + 100, 8f, 8f, paint)
            }
            drawLabel(canvas, DropletKeys.cased(choice, model.page, model.shift), x + p.cell / 2, p.y0 + 59, 52f, WHITE)
        }
        if (p.multiple) {
            drawLabel(canvas, DropletKeys.cased(p.ch, model.page, model.shift), p.cx, p.cy, 48f, WHITE)
        }
        canvas.restoreToCount(layer)
        canvas.restore()
    }

    private fun lighter(color: Int): Int {
        fun channel(shift: Int) = min(255, ((color shr shift and 0xff) * 1.3f).roundToInt()) shl shift
        return (0xff shl 24) or channel(16) or channel(8) or channel(0)
    }

    private companion object {
        const val WHITE = -1
        const val FONT = "droplet/SourceSansPro-Light.otf"
        val TICKS = listOf(floatArrayOf(0f, 8f), floatArrayOf(38.4f, 140f), floatArrayOf(115.2f, 268f))
    }
}
