package run.w10m.app

import android.graphics.Rect
import android.os.Handler
import android.os.SystemClock
import android.util.Log
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.roundToInt
import kotlin.math.roundToLong

/** A screen of Windows: its size, and whether it begins below Android's bar and the camera. */
data class Shape(val width: Int, val height: Int, val belowBars: Boolean) {
    /** So many of its pixels are one of Windows' units. */
    val unit = scale(width, height) / 100f

    companion object {
        private val SCALES = intArrayOf(100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500)
        private val LIMITS = intArrayOf(120, 139, 163, 178, 213, 232, 275, 325, 375, 425, 450)

        /** What Windows makes of a screen of that size, in percent. The same as kernel/src/win32k/panel.cpp, where the reasons are. */
        fun scale(width: Int, height: Int): Int {
            val mm = 5.2 * 25.4 / hypot(width.toDouble(), height.toDouble())
            val wanted = listOf(width, height).sumOf { px ->
                val dpi = px * 254 / (maxOf(1, (px * mm).roundToLong().toInt()) * 10)
                dpi * 180 * 100 / (280 * 96)
            } / 2
            val room = SCALES.indices.last { it == 0 || minOf(width, height) * 100 / SCALES[it] >= 320 && maxOf(width, height) * 100 / SCALES[it] >= 480 }
            return SCALES[minOf(room, LIMITS.count { wanted >= it })]
        }
    }
}

/**
 * The bar with Windows' three keys at the foot of its screen. The shell in dwm draws it, slides it away when the user swipes it up,
 * and tells nobody outside of Windows. So it is looked for in the picture, by its three signs; then it does not matter who has
 * hidden it: the user, a film, the lock screen. Details: docs/research/08-input.md, section 8.
 *
 * All places here are in Windows' units, from the top of the bar and from 180 left of the middle of the screen: the three keys
 * stay together in the middle, however wide the screen is.
 */
class Keys(private val main: Handler, private val frame: () -> Frame?, private val changed: () -> Unit) {
    /** [down]: how far it has slid out of the screen. [back] and [sign] are its colours. */
    data class Place(val down: Float, val back: Int, val sign: Int)

    /** Null: there is none. For the main thread, as is what follows. */
    var place: Place? = null
        private set

    /** The last colours that were seen. */
    var last: Place? = null
        private set

    /** The user has swiped it away; in the other cases in which it is not there, Windows has done that. */
    var away = false
        private set
    private var swiped = 0L

    /** What the link's thread has seen last. */
    @Volatile private var seen: Place? = null

    /** The memory is Windows', which may draw just while it is looked at. So whatever is new is looked at once more. */
    private val again = Runnable { frame()?.let(::look) }

    /** The user's finger pulls the bar up. */
    fun swiped() {
        swiped = SystemClock.uptimeMillis()
    }

    @Volatile private var shape = Shape(Session.WIDTH, Session.HEIGHT, false)

    /** On the link's thread: this part of the picture is new. */
    fun drawn(f: Frame, part: Rect?) {
        if (part == null || part.bottom > f.height - HIGH * unit(f)) look(f)
    }

    private fun unit(f: Frame): Float {
        if (shape.width != f.width || shape.height != f.height) shape = Shape(f.width, f.height, false)
        return shape.unit
    }

    private fun look(f: Frame) {
        val now = find(f, unit(f))
        if (now == seen) return
        seen = now
        if (Log.isLoggable(TAG, Log.DEBUG)) Log.d(TAG, "$now")
        main.post { become(now) }
    }

    private fun become(now: Place?) {
        main.removeCallbacks(again)
        main.postDelayed(again, 150)
        val was = place
        if (now == was) return
        place = now
        if (now != null) last = now
        if (now != null) away = false else if (was != null) away = SystemClock.uptimeMillis() - swiped < 2000
        changed()
    }

    /** There is no Windows any more. */
    fun gone() {
        main.removeCallbacks(again)
        seen = null
        place = null
        last = null
        away = false
    }

    companion object {
        private const val TAG = "W10M.keys"

        /** The bar's height, and the width of each key; its sign is in the middle, in a square of [SIGN]. */
        const val HIGH = 48
        const val CELL = 112
        const val SIGN = 24

        /** Where the sign of the last key ends, from the middle of the screen: what is right of it is free. */
        const val TAKEN = 122

        /** How far below the edge the bar may be to be known by what is left of it. */
        private const val LEAST = 22

        /** Points of each sign, x and y, the topmost first, and points beside it. */
        private class Sign(val on: FloatArray, val off: FloatArray)

        private val SIGNS = arrayOf(
            // Back
            Sign(floatArrayOf(66.9f, 16f, 62.9f, 20f, 62f, 24f, 68f, 24f, 76f, 24f, 63.9f, 29f, 66.9f, 32f), floatArrayOf(58f, 18f, 74f, 19f, 68f, 20.5f, 68f, 27.5f, 58f, 30f)),
            // Start
            Sign(floatArrayOf(183.5f, 18f, 173.5f, 19.5f, 173.5f, 27f, 183.5f, 28f), floatArrayOf(178.1f, 18f, 166f, 23.4f, 173.5f, 23.4f, 183.5f, 23.4f, 192.5f, 23.4f, 178.1f, 28f)),
            // Search
            Sign(floatArrayOf(295.1f, 14.6f, 288.9f, 20.9f, 301.4f, 20.9f, 295.1f, 27.1f, 286.6f, 29.4f), floatArrayOf(287f, 15f, 295.1f, 20.9f, 284f, 24f, 292f, 31f)),
        )

        private fun apart(a: Int, b: Int) = abs((a shr 16 and 0xFF) - (b shr 16 and 0xFF)) + abs((a shr 8 and 0xFF) - (b shr 8 and 0xFF)) + abs((a and 0xFF) - (b and 0xFF))

        private fun find(f: Frame, unit: Float): Place? {
            val left = f.width / 2f - 180 * unit
            val top = f.height - HIGH * unit

            /** The colour there, -1 below the screen. */
            fun at(x: Float, y: Float, down: Int): Int {
                val row = (top + y * unit).toInt() + down
                if (row >= f.height) return -1
                val v = f.memory.getInt(row * f.stride + (left + x * unit).toInt().coerceIn(0, f.width - 1) * 4) // blue, green, red, nothing
                return (v ushr 24) or (v ushr 8 and 0xFF00) or (v shl 8 and 0xFF0000)
            }

            fun there(down: Int): Boolean {
                val back = at(122f, 24f, down)
                for (s in SIGNS) {
                    val sign = at(s.on[0], s.on[1], down)
                    val far = apart(sign, back)
                    if (back < 0 || sign < 0 || far < 90) return false
                    for (i in s.on.indices step 2) at(s.on[i], s.on[i + 1], down).let { if (it >= 0 && apart(it, sign) * 3 > far) return false }
                    for (i in s.off.indices step 2) at(s.off[i], s.off[i + 1], down).let { if (it >= 0 && apart(it, back) * 8 > far) return false }
                }
                return true
            }

            fun place(down: Int) = Place(down / unit, at(122f, 24f, down) or (0xFF shl 24), at(183.5f, 18f, down) or (0xFF shl 24))
            if (there(0)) return place(0)
            // The strokes are some pixels wide, so several places next to each other fit: the middle one is meant.
            val most = (LEAST * unit).roundToInt()
            val first = (1..most).firstOrNull(::there) ?: return null
            var end = first
            while (end < most && there(end + 1)) end++
            return place((first + end) / 2)
        }
    }
}
