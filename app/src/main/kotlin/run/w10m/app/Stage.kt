package run.w10m.app

import android.animation.ValueAnimator
import android.annotation.SuppressLint
import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.res.ColorStateList
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.BatteryManager
import android.text.format.DateFormat
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.animation.PathInterpolator
import android.widget.FrameLayout
import android.widget.ImageView
import java.util.Date
import kotlin.math.abs

/**
 * Where the app's own pages are: exactly where Windows' screen is, with a status bar like Windows' above them and its three keys
 * below, and black around it. Who goes from Windows to the settings and back sees the page change, and nothing else.
 *
 * The keys go away when they are swiped up, and come back with a finger that comes up from the edge, as in Windows; and Windows'
 * own go and come with them.
 */
@SuppressLint("ViewConstructor")
class Stage(private val activity: Activity, private val look: Look, private val body: View, back: () -> Unit, start: () -> Unit, search: () -> Unit) : FrameLayout(activity) {
    private val session = Session.get(activity)
    private val strip = Strip(activity, look)
    private val foot = FrameLayout(activity)
    private val high = look.epx(Keys.HIGH)

    /** What the keyboard takes of the page. */
    private var keyboard = 0

    /** Whether the keys are swiped away. */
    private var away = session.state == Session.State.Running && session.keys.away
    private var moves: ValueAnimator? = null

    /** As large as the parent allows in the shape of Windows' screen; the same as [Screen]. */
    private val page = object : FrameLayout(activity) {
        override fun onMeasure(w: Int, h: Int) {
            // A part of Android's screen has another shape: there the page takes what it gets, or its texts would not fit.
            if (activity.isInMultiWindowMode) return super.onMeasure(w, h)
            val (most, high) = MeasureSpec.getSize(w) to MeasureSpec.getSize(h)
            val scale = minOf(most.toFloat() / look.shape.width, high.toFloat() / look.shape.height)
            super.onMeasure(
                MeasureSpec.makeMeasureSpec(Math.round(look.shape.width * scale), MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(Math.round(look.shape.height * scale), MeasureSpec.EXACTLY),
            )
        }
    }

    init {
        setBackgroundColor(Color.BLACK)
        page.setBackgroundColor(look.chrome)
        page.addView(body, LayoutParams(MATCH_PARENT, MATCH_PARENT).apply { topMargin = look.epx(STRIP) })
        page.addView(strip, LayoutParams(MATCH_PARENT, look.epx(STRIP)))
        page.addView(foot, LayoutParams(MATCH_PARENT, high, Gravity.BOTTOM))
        addView(page, LayoutParams(MATCH_PARENT, MATCH_PARENT, Gravity.CENTER))

        // The bar has the colours that Windows' own has now: the user can choose them there.
        val like = session.keys.last
        foot.setBackgroundColor(like?.back ?: look.foot)
        val sign = like?.sign ?: if (look.colors.light) look.fore else 0xFFBFBFBF.toInt()
        for ((i, key) in listOf(Triple(R.drawable.ic_key_back, R.string.back, back), Triple(R.drawable.ic_key_start, R.string.key_start, start), Triple(R.drawable.ic_key_search, R.string.key_search, search)).withIndex()) {
            val (what, says, tap) = key
            foot.addView(ImageView(activity).apply {
                setImageResource(what)
                imageTintList = ColorStateList.valueOf(sign)
                contentDescription = activity.getString(says)
                val side = look.epx((Keys.CELL - Keys.SIGN) / 2)
                val above = look.epx((Keys.HIGH - Keys.SIGN) / 2)
                setPadding(side, above, side, above)
                // Nothing is to be seen of the finger, as on Windows' keys; they vibrate.
                setOnClickListener {
                    performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
                    tap()
                }
            }, LayoutParams(look.epx(Keys.CELL), high, Gravity.CENTER_HORIZONTAL).apply { leftMargin = look.epx((i - 1) * Keys.CELL) })
        }
        foot.isClickable = true
        put(if (away) 1f else 0f)

        setOnApplyWindowInsetsListener { v, insets ->
            val part = activity.isInMultiWindowMode // Android's bars stay then
            val top = if (part) Bars.above(insets) else if (look.shape.belowBars) Bars.top(v, insets) else 0
            val bottom = if (part) Bars.below(v, insets) else 0
            if (paddingTop != top || paddingBottom != bottom) setPadding(0, top, 0, bottom)
            keyboard = Bars.keyboard(v, insets)
            fit()
            insets
        }
    }

    /** The activity's page is this, without Android's bars, as with Windows. */
    fun open() {
        activity.setContentView(this)
        Bars.under(activity.window)
        Bars.dress(activity.window, false)
        Bars.hide(activity.window)
    }

    /** The page comes as one comes in Windows, and what is around it stays. */
    fun arrive() = look.come(body, deeper = true)

    val keyboardUp get() = keyboard > 0

    override fun onLayout(changed: Boolean, l: Int, t: Int, r: Int, b: Int) {
        super.onLayout(changed, l, t, r, b)
        if (changed) post(::fit)
    }

    /** The page ends where the keys begin, or the keyboard. */
    private fun fit() {
        val covered = keyboard - (height - page.bottom)
        val end = maxOf(covered, if (away) 0 else high)
        val params = body.layoutParams as LayoutParams
        if (params.bottomMargin == end) return
        params.bottomMargin = end
        body.requestLayout()
    }

    private fun put(gone: Float) {
        foot.translationY = gone * high
        foot.visibility = if (gone == 1f) View.INVISIBLE else View.VISIBLE
    }

    private fun slide(off: Boolean) {
        if (off == away) return
        away = off
        session.putKeys(off)
        moves?.cancel()
        // The page is there already where the keys go, and gives way when they are back.
        if (off) fit()
        moves = ValueAnimator.ofFloat(foot.translationY / high, if (off) 1f else 0f).apply {
            duration = if (off) LEAVES else COMES
            interpolator = if (off) FALL else GLIDE
            addUpdateListener {
                put(it.animatedValue as Float)
                if (it.animatedFraction == 1f) fit()
            }
            start()
        }
    }

    // ── The finger ──────────────────────────────────────────────────────────

    private var x = 0f
    private var y = 0f
    private var pulls = false
    private var pulled = false

    /** Whether this finger has just moved the keys: then nobody else gets it. */
    private fun pull(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                x = e.x
                y = e.y
                pulls = y > page.bottom - if (away) look.epx(EDGE) else high
                pulled = false
            }
            MotionEvent.ACTION_MOVE -> if (pulls && !pulled && y - e.y > look.epx(8) && y - e.y > abs(e.x - x)) {
                pulled = true
                slide(!away)
            }
        }
        return pulled
    }

    /** A list below the finger that begins to move does not get it when it came from the edge. */
    override fun requestDisallowInterceptTouchEvent(no: Boolean) {
        if (!pulls) super.requestDisallowInterceptTouchEvent(no)
    }

    override fun onInterceptTouchEvent(e: MotionEvent) = pull(e)

    @SuppressLint("ClickableViewAccessibility") // the keys can be tapped
    override fun onTouchEvent(e: MotionEvent): Boolean {
        pull(e)
        return true
    }

    private companion object {
        /** The height of Windows' status bar. */
        const val STRIP = 24

        /** So near to the edge a finger has to begin to bring the keys back. */
        const val EDGE = 24

        /** As Windows' own bar moves. */
        const val COMES = 250L
        const val LEAVES = 170L
        val GLIDE = PathInterpolator(0.1f, 0.9f, 0.2f, 1f)
        val FALL = PathInterpolator(0.7f, 0f, 1f, 0.5f)
    }
}

/** Windows' status bar with what a phone tells: Wi-Fi, the battery and the time. The signs are Windows' own. */
@SuppressLint("ViewConstructor")
private class Strip(context: Context, private val look: Look) : View(context) {
    private val signs = Look.signs(context)
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = look.part(0.75f) }
    private val letters = look.text(15f).typeface
    private var battery = ""
    private var wifi = ""

    private val broadcasts = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            if (intent.action == Intent.ACTION_BATTERY_CHANGED) charge(intent)
            invalidate()
        }
    }

    private val networks = object : ConnectivityManager.NetworkCallback() {
        override fun onCapabilitiesChanged(network: android.net.Network, now: NetworkCapabilities) = connected(now.hasTransport(NetworkCapabilities.TRANSPORT_WIFI))
        override fun onLost(network: android.net.Network) = connected(false)
    }

    private fun connected(yes: Boolean) {
        wifi = if (yes) "\uEC3F" else ""
        postInvalidate()
    }

    /** Ten steps of the battery, and ten with a plug beside it. A device without one has an empty one, as in Windows. */
    private fun charge(i: Intent) {
        val whole = i.getIntExtra(BatteryManager.EXTRA_SCALE, 0)
        val there = i.getBooleanExtra(BatteryManager.EXTRA_PRESENT, true) && whole > 0
        val step = if (there) i.getIntExtra(BatteryManager.EXTRA_LEVEL, 0) * 10 / whole else 0
        battery = ((if (i.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0) 0xEBAB else 0xEBA0) + step.coerceIn(0, 10)).toChar().toString()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        context.registerReceiver(broadcasts, IntentFilter(Intent.ACTION_BATTERY_CHANGED).apply {
            addAction(Intent.ACTION_TIME_TICK)
            addAction(Intent.ACTION_TIME_CHANGED)
            addAction(Intent.ACTION_TIMEZONE_CHANGED)
        })?.let(::charge)
        context.getSystemService(ConnectivityManager::class.java).registerDefaultNetworkCallback(networks)
    }

    override fun onDetachedFromWindow() {
        context.unregisterReceiver(broadcasts)
        context.getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(networks)
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        // Its sizes were measured, too.
        paint.typeface = letters
        paint.textSize = look.epx(13f)
        paint.textAlign = Paint.Align.RIGHT
        canvas.drawText(DateFormat.format("H:mm", Date()).toString(), width - look.epx(12.6f), look.epx(16.6f), paint) // as the image has it, whatever Android's is
        if (signs == null) return
        paint.typeface = signs
        paint.textSize = look.epx(16f)
        paint.textAlign = Paint.Align.LEFT
        canvas.drawText(battery, width - look.epx(74f), look.epx(20f), paint)
        canvas.drawText(wifi, look.epx(9f), look.epx(20f), paint)
    }
}
