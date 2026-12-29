package org.cddaplayer.app

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.RadialGradient
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/** Replaces the alpha byte of an ARGB color while preserving its RGB channels. */
private fun colorWithAlpha(color: Int, alpha: Int): Int =
    (color and 0x00ffffff) or (alpha.coerceIn(0, 255) shl 24)

/**
 * Draws the receiver's brushed-metal panel background, including its frame
 * and corner screws. The drawable uses its current bounds, so it scales with
 * the view without caching size-dependent geometry.
 */
internal class BrushedMetalDrawable(
    private val topColor: Int,
    private val bottomColor: Int,
    private val edgeColor: Int
) : Drawable() {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)

    override fun draw(canvas: Canvas) {
        val area = bounds
        paint.shader = LinearGradient(
            area.left.toFloat(),
            area.top.toFloat(),
            area.left.toFloat(),
            area.bottom.toFloat(),
            topColor,
            bottomColor,
            Shader.TileMode.CLAMP
        )
        canvas.drawRect(area, paint)
        paint.shader = null

        // Alternating faint lines simulate brushed grain without bitmap assets.
        for (y in area.top until area.bottom step 3) {
            val alpha = 4 + ((y * 31 + 17) and 0x0f)
            paint.color = if (y % 2 == 0) Color.argb(alpha, 255, 255, 255)
            else Color.argb(alpha, 0, 0, 0)
            canvas.drawLine(area.left.toFloat(), y.toFloat(), area.right.toFloat(), y.toFloat(), paint)
        }
        paint.color = edgeColor
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 1.5f
        canvas.drawRect(area.left + 1f, area.top + 1f, area.right - 1f, area.bottom - 1f, paint)
        paint.style = Paint.Style.FILL

        val screwRadius = min(area.width(), area.height()) * 0.012f
        val offset = screwRadius * 2.2f
        val screws = arrayOf(
            offset to offset,
            area.right - area.left - offset to offset,
            offset to area.bottom - area.top - offset,
            area.right - area.left - offset to area.bottom - area.top - offset
        )
        screws.forEach { (xOffset, yOffset) ->
            val x = area.left + xOffset
            val y = area.top + yOffset
            paint.shader = RadialGradient(
                x - screwRadius * 0.25f,
                y - screwRadius * 0.3f,
                screwRadius * 1.8f,
                intArrayOf(Color.rgb(120, 120, 116), Color.rgb(28, 29, 29)),
                null,
                Shader.TileMode.CLAMP
            )
            canvas.drawCircle(x, y, screwRadius, paint)
            paint.shader = null
            paint.color = Color.argb(190, 8, 9, 9)
            paint.strokeWidth = maxOf(1f, screwRadius * 0.12f)
            canvas.drawLine(
                x - screwRadius * 0.42f,
                y + screwRadius * 0.42f,
                x + screwRadius * 0.42f,
                y - screwRadius * 0.42f,
                paint
            )
        }
        paint.color = Color.WHITE
    }

    override fun setAlpha(alpha: Int) {
        paint.alpha = alpha
        invalidateSelf()
    }

    override fun setColorFilter(colorFilter: ColorFilter?) {
        paint.colorFilter = colorFilter
        invalidateSelf()
    }

    @Deprecated("Deprecated in Java")
    override fun getOpacity(): Int = PixelFormat.OPAQUE
}

/** Paints a compact-disc illustration whose tint follows the selected theme. */
internal class DiscArtView(context: Context) : View(context) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private var accent = Color.rgb(225, 183, 104)

    /** Changes the disc tint and schedules a redraw. */
    fun setAccent(color: Int) {
        accent = color
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val cx = width / 2f
        val cy = height / 2f
        val radius = min(width, height) * 0.44f
        paint.shader = RadialGradient(
            cx - radius * 0.3f,
            cy - radius * 0.35f,
            radius * 1.7f,
            intArrayOf(Color.WHITE, Color.rgb(180, 184, 181), Color.rgb(78, 83, 83)),
            null,
            Shader.TileMode.CLAMP
        )
        canvas.drawCircle(cx, cy, radius, paint)

        paint.shader = null
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = radius * 0.012f
        paint.color = Color.argb(115, 54, 58, 57)
        for (ring in 1..7) {
            canvas.drawCircle(cx, cy, radius * (0.42f + ring * 0.065f), paint)
        }

        paint.style = Paint.Style.FILL
        paint.shader = LinearGradient(
            cx - radius,
            cy - radius,
            cx + radius,
            cy + radius,
            intArrayOf(
                colorWithAlpha(accent, 0),
                colorWithAlpha(accent, 105),
                colorWithAlpha(accent, 0)
            ),
            floatArrayOf(0f, 0.52f, 1f),
            Shader.TileMode.CLAMP
        )
        canvas.drawCircle(cx, cy, radius * 0.96f, paint)

        paint.shader = RadialGradient(
            cx,
            cy,
            radius * 0.27f,
            intArrayOf(Color.rgb(120, 124, 121), Color.rgb(30, 32, 31)),
            null,
            Shader.TileMode.CLAMP
        )
        canvas.drawCircle(cx, cy, radius * 0.27f, paint)
        paint.shader = null
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = radius * 0.035f
        paint.color = Color.rgb(42, 45, 44)
        canvas.drawCircle(cx, cy, radius * 0.115f, paint)
        paint.style = Paint.Style.FILL
        paint.color = Color.rgb(9, 10, 10)
        canvas.drawCircle(cx, cy, radius * 0.075f, paint)
        paint.color = colorWithAlpha(Color.WHITE, 125)
        canvas.drawCircle(cx - radius * 0.55f, cy - radius * 0.58f, radius * 0.035f, paint)
    }
}

/**
 * Draws a receiver-style segmented spectrum meter.
 *
 * The bars are a decorative activity animation rather than measured audio
 * frequencies. While active, a delayed invalidation advances the animation
 * without keeping a separate timer alive while playback is paused.
 */
internal class SpectrumMeterView(context: Context) : View(context) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private var active = false
    private var accent = Color.rgb(247, 183, 89)
    private var dim = Color.rgb(77, 58, 37)

    /** Applies the lit and unlit segment colors. */
    fun setPalette(accentColor: Int, dimColor: Int) {
        accent = accentColor
        dim = dimColor
        invalidate()
    }

    /** Starts or freezes the spectrum animation. */
    fun setActive(isActive: Boolean) {
        active = isActive
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val count = 12
        val gap = width * 0.035f
        val barWidth = (width - gap * (count - 1)) / count
        val phase = if (active) SystemClock.uptimeMillis() / 240f else 0f
        for (bar in 0 until count) {
            val x = bar * (barWidth + gap)
            val availableHeight = height * (0.54f + 0.4f * (bar % 5) / 4f)
            val segments = 9
            val segmentGap = height * 0.025f
            val segmentHeight = (availableHeight - segmentGap * (segments - 1)) / segments
            val wave = if (active) {
                (0.5 + 0.5 * sin(phase + bar * 0.82f)).toFloat()
            } else {
                0.18f + 0.08f * (bar % 3)
            }
            val litSegments = (2 + wave * (segments - 2)).toInt()
            for (segment in 0 until segments) {
                val top = height - (segment + 1) * (segmentHeight + segmentGap)
                paint.color = if (segment < litSegments) accent else dim
                paint.alpha = if (segment < litSegments) 245 else 150
                val radius = barWidth * 0.16f
                canvas.drawRoundRect(
                    x,
                    top,
                    x + barWidth,
                    top + segmentHeight,
                    radius,
                    radius,
                    paint
                )
            }
        }
        if (active) postInvalidateDelayed(90)
    }
}

/**
 * Custom volume control with a 270-degree arc, keyboard focus, and click semantics.
 *
 * Volume changes are normalized to [0, 1]; listeners can distinguish live
 * movement from the final value committed when the user's finger is released.
 */
internal class VolumeDialView(context: Context) : View(context) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private var accent = Color.rgb(225, 183, 104)

    /** Current linear volume fraction, clamped to the supported range. */
    var volume: Float = 0.72f
        set(value) {
            field = value.coerceIn(0f, 1f)
            contentDescription = "Volume ${(field * 100).toInt()} percent"
            invalidate()
        }
        /** Called during pointer movement so audio output can respond immediately. */
    var onVolumeChanged: ((Float) -> Unit)? = null

        /** Called when the user releases the dial, suitable for persisting preferences. */
        var onVolumeCommitted: ((Float) -> Unit)? = null

    init {
        isFocusable = true
        contentDescription = "Volume 72 percent"
    }

    /** Updates the dial's highlighted ticks and pointer color. */
    fun setAccent(color: Int) {
        accent = color
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val cx = width / 2f
        val cy = height / 2f
        val radius = min(width, height) * 0.36f
        val tickRadius = radius * 1.34f
        for (index in 0..24) {
            val angle = Math.toRadians((135 + index * 11.25).toDouble())
            val inner = tickRadius * if (index % 3 == 0) 0.86f else 0.91f
            paint.color = if (index / 24f <= volume) accent else Color.argb(100, 190, 169, 128)
            paint.strokeWidth = if (index % 3 == 0) radius * 0.04f else radius * 0.022f
            canvas.drawLine(
                cx + cos(angle).toFloat() * inner,
                cy + sin(angle).toFloat() * inner,
                cx + cos(angle).toFloat() * tickRadius,
                cy + sin(angle).toFloat() * tickRadius,
                paint
            )
        }

        paint.shader = LinearGradient(
            cx - radius,
            cy - radius,
            cx + radius,
            cy + radius,
            intArrayOf(Color.rgb(24, 25, 25), Color.rgb(111, 111, 106), Color.rgb(20, 21, 21)),
            null,
            Shader.TileMode.CLAMP
        )
        canvas.drawCircle(cx, cy, radius * 1.15f, paint)
        paint.shader = RadialGradient(
            cx - radius * 0.22f,
            cy - radius * 0.24f,
            radius * 1.5f,
            intArrayOf(Color.rgb(91, 91, 86), Color.rgb(41, 42, 41), Color.rgb(17, 18, 18)),
            null,
            Shader.TileMode.CLAMP
        )
        canvas.drawCircle(cx, cy, radius, paint)
        paint.shader = null
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = radius * 0.035f
        paint.color = accent
        canvas.drawCircle(cx, cy, radius * 0.94f, paint)
        paint.style = Paint.Style.FILL

        val pointerAngle = Math.toRadians((135 + volume * 270).toDouble())
        paint.color = Color.rgb(235, 226, 202)
        paint.strokeWidth = radius * 0.055f
        canvas.drawLine(
            cx,
            cy,
            cx + cos(pointerAngle).toFloat() * radius * 0.7f,
            cy + sin(pointerAngle).toFloat() * radius * 0.7f,
            paint
        )
        paint.color = accent
        canvas.drawCircle(cx, cy, radius * 0.09f, paint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.action) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> {
                val dx = event.x - width / 2f
                val dy = event.y - height / 2f
                var angle = Math.toDegrees(atan2(dy.toDouble(), dx.toDouble())).toFloat()
                if (angle < 0) angle += 360f
                // Map the visible 135..405 degree sweep to 0..1; the arc's
                // unpainted gap naturally clamps to one of the two endpoints.
                val offset = (angle - 135f + 360f) % 360f
                volume = (offset / 270f).coerceIn(0f, 1f)
                onVolumeChanged?.invoke(volume)
                return true
            }
            MotionEvent.ACTION_UP -> {
                onVolumeCommitted?.invoke(volume)
                performClick()
                return true
            }
            MotionEvent.ACTION_CANCEL -> return true
        }
        return false
    }

    override fun performClick(): Boolean {
        super.performClick()
        return true
    }
}
