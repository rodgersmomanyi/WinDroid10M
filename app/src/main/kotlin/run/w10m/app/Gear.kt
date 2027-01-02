package run.w10m.app

import android.annotation.SuppressLint
import android.content.Context
import android.content.res.ColorStateList
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.ViewConfiguration
import android.view.accessibility.AccessibilityManager
import android.widget.FrameLayout
import kotlin.math.hypot

/**
 * The key for the app's own settings, in Windows' bar of keys, to the right of the search. It is there as long as the bar is, but to be
 * seen only for a while: when the bar comes, and after a tap on its place. A tap while it is to be seen opens the settings. What
 * moves on it is Windows', as the finger that swipes the bar away.
 */
@SuppressLint("ViewConstructor")
class Gear(context: Context, private val look: Look, private val screen: Screen, private val open: () -> Unit) : FrameLayout(context) {
    private val sign = look.icon(R.drawable.ic_key_settings, 0)
    private val far = ViewConfiguration.get(context).scaledTouchSlop
    private val fade = Runnable { hide() }
    private var shown = false

    /** Whether it has been seen since Windows has started. */
    var known = false

    init {
        visibility = GONE
        contentDescription = context.getString(R.string.settings_title)
        isClickable = true
        isFocusable = false // the keys of a keyboard are Windows'
        // Android leaves out of the picture what no view above the screen draws, and does not look again when the sign moves: all of this counts.
        setWillNotDraw(false)
        sign.alpha = 0f
        addView(sign, LayoutParams(look.epx(Keys.SIGN), look.epx(Keys.SIGN), Gravity.CENTER_VERTICAL or Gravity.END))
    }

    /** The bar is there now, or not. [never]: this Windows has not shown it yet. */
    fun follow(bar: Keys.Place?, never: Boolean) {
        if (never) known = false
        if (bar == null) {
            hide(0)
            visibility = GONE
            return
        }
        // From the last sign of Windows to the edge.
        val high = look.epx(Keys.HIGH)
        val wide = screen.width / 2 - look.epx(Keys.TAKEN)
        if (wide <= 0) return
        val place = layoutParams as LayoutParams
        if (place.width != wide || place.height != high) {
            place.width = wide
            place.height = high
            layoutParams = place
            (sign.layoutParams as LayoutParams).rightMargin = (wide - look.epx(Keys.SIGN)) / 2
        }
        val around = screen.parent as FrameLayout
        x = (around.left + screen.right - wide).toFloat()
        y = (around.top + screen.bottom - high).toFloat()
        // It goes with the bar, and is cut off with it at the lower edge of Windows' screen.
        sign.translationY = look.epx(bar.down)
        sign.imageTintList = ColorStateList.valueOf(bar.sign)
        if (visibility != VISIBLE) {
            visibility = VISIBLE
            show(if (known) AGAIN else FIRST)
            known = true
        }
    }

    private fun show(ms: Long) {
        shown = true
        sign.animate().alpha(1f).setDuration(FADE)
        removeCallbacks(fade)
        postDelayed(fade, ms)
    }

    fun hide(ms: Long = FADE) {
        shown = false
        removeCallbacks(fade)
        sign.animate().cancel()
        if (ms == 0L) sign.alpha = 0f else sign.animate().alpha(0f).setDuration(ms)
    }

    override fun performClick(): Boolean {
        super.performClick()
        performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
        // Who hears the screen does not have to look for it first.
        if (shown || context.getSystemService(AccessibilityManager::class.java).isTouchExplorationEnabled) open() else show(AGAIN)
        return true
    }

    private var began: MotionEvent? = null
    private var passes = false

    private fun pass(e: MotionEvent) {
        val there = MotionEvent.obtain(e)
        val around = screen.parent as FrameLayout
        there.offsetLocation(x - around.left - screen.left, y - around.top - screen.top)
        screen.onTouchEvent(there)
        there.recycle()
    }

    @SuppressLint("ClickableViewAccessibility") // a tap goes to performClick()
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                began?.recycle()
                began = MotionEvent.obtain(e)
                passes = false
                return true
            }
            MotionEvent.ACTION_MOVE, MotionEvent.ACTION_POINTER_DOWN -> if (!passes) began?.let {
                if (e.actionMasked != MotionEvent.ACTION_MOVE || hypot(e.x - it.x, e.y - it.y) > far) {
                    passes = true
                    pass(it)
                }
            }
            MotionEvent.ACTION_UP -> if (!passes) performClick()
        }
        if (passes) pass(e)
        return true
    }

    private companion object {
        /** So long it is to be seen in ms: when Windows has started, and later. */
        const val FIRST = 5000L
        const val AGAIN = 3000L
        const val FADE = 150L
    }
}
