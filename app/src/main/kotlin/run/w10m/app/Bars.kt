package run.w10m.app

import android.annotation.TargetApi
import android.app.Activity
import android.content.Context
import android.graphics.Point
import android.os.Build
import android.view.Display
import android.view.View
import android.view.Window
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager

/**
 * Android's bars and the camera at the edges of the screen. Android 11 has a new way for everything here; the versions before it
 * do the same in the old one.
 */
@Suppress("DEPRECATION")
object Bars {
    private const val GONE = View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY

    /** The bars' places, whether they are to be seen or not. Before Android 11 the window keeps them from its views, and only the root tells. */
    private fun places(view: View): WindowInsets? = view.rootWindowInsets

    /** The place that the bar and the camera take of the screen at its top, whether the bar is to be seen or not. */
    fun top(view: View, insets: WindowInsets): Int =
        if (Build.VERSION.SDK_INT >= 30) place(insets)
        else maxOf(places(view)?.stableInsetTop ?: 0, camera(insets))

    @TargetApi(30)
    private fun place(insets: WindowInsets): Int =
        insets.getInsetsIgnoringVisibility(WindowInsets.Type.statusBars() or WindowInsets.Type.displayCutout()).top

    /** What the bars take at the top, and [below] at the bottom, as long as they are to be seen. */
    fun above(insets: WindowInsets): Int =
        if (Build.VERSION.SDK_INT >= 30) insets.getInsets(WindowInsets.Type.systemBars()).top else insets.systemWindowInsetTop

    fun below(view: View, insets: WindowInsets): Int =
        if (Build.VERSION.SDK_INT >= 30) insets.getInsets(WindowInsets.Type.systemBars()).bottom else minOf(insets.systemWindowInsetBottom, places(view)?.stableInsetBottom ?: 0)

    /** How high the keyboard is; the bar below it is a part of that. Before Android 11 only a window that gives way to it hears this: [under]. */
    fun keyboard(view: View, insets: WindowInsets): Int =
        if (Build.VERSION.SDK_INT >= 30) insets.getInsets(WindowInsets.Type.ime()).bottom
        else insets.systemWindowInsetBottom.let { if (it > (places(view)?.stableInsetBottom ?: 0)) it else 0 }

    fun camera(insets: WindowInsets): Int = if (Build.VERSION.SDK_INT >= 28) insets.displayCutout?.safeInsetTop ?: 0 else 0

    class Whole(val width: Int, val height: Int, val top: Int)

    /** The whole screen, and what [top] says of it, without a window. */
    fun screen(context: Context): Whole {
        val windows = context.getSystemService(WindowManager::class.java)
        if (Build.VERSION.SDK_INT >= 30) return windows.maximumWindowMetrics.run { Whole(bounds.width(), bounds.height(), place(windowInsets)) }
        val display = windows.defaultDisplay
        val size = Point().also(display::getRealSize)
        // Android makes its bar as high as the camera is; only Android 10 and later say how high that is.
        val bar = context.resources.getIdentifier("status_bar_height", "dimen", "android").let { if (it == 0) 0 else context.resources.getDimensionPixelSize(it) }
        val camera = if (Build.VERSION.SDK_INT >= 29) display.cutout?.safeInsetTop ?: 0 else 0
        return Whole(size.x, size.y, maxOf(bar, camera))
    }

    fun display(activity: Activity): Display? = if (Build.VERSION.SDK_INT >= 30) activity.display else activity.windowManager.defaultDisplay

    /** The page goes on under the bars. */
    fun under(window: Window) {
        if (Build.VERSION.SDK_INT >= 30) window.setDecorFitsSystemWindows(false)
        else {
            flags(window, View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION, true)
            window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE)
        }
        // Nothing that can be read is under the bar at the bottom: no veil there.
        if (Build.VERSION.SDK_INT >= 29) window.isNavigationBarContrastEnforced = false
    }

    /** Dark signs in the bars over a [light] page, and the other way round. */
    fun dress(window: Window, light: Boolean) {
        if (Build.VERSION.SDK_INT >= 30) {
            val both = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
            window.insetsController?.setSystemBarsAppearance(if (light) both else 0, both)
        } else flags(window, View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR, light)
    }

    /** Without the bars, until the user pulls them in, and then only for a moment. */
    fun hide(window: Window, yes: Boolean = true) {
        if (Build.VERSION.SDK_INT >= 30) window.insetsController?.apply {
            systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            if (yes) hide(WindowInsets.Type.systemBars()) else show(WindowInsets.Type.systemBars())
        } else {
            val view = window.decorView
            // These Androids take it back from the window at the home key, and 8.1 also when the keyboard comes. So the window says it again:
            // at once, for the time after the keyboard, and when it is back in front.
            if (view.getTag(R.id.bars_hidden) == null) {
                fun again() = if (hidden(window)) flags(window, GONE, true) else Unit
                view.setOnSystemUiVisibilityChangeListener { again() }
                view.viewTreeObserver.addOnWindowFocusChangeListener { front -> if (front) again() }
            }
            view.setTag(R.id.bars_hidden, yes)
            flags(window, GONE, yes)
        }
    }

    private fun hidden(window: Window) = window.decorView.getTag(R.id.bars_hidden) == true

    /** A [dialog]'s window: the bars that the page below it has hidden stay hidden. */
    fun hideAs(page: Window, dialog: Window) {
        if (Build.VERSION.SDK_INT >= 30) dialog.insetsController?.apply {
            systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            val now = page.decorView.rootWindowInsets ?: return@apply
            for (bar in listOf(WindowInsets.Type.statusBars(), WindowInsets.Type.navigationBars())) if (!now.isVisible(bar)) hide(bar)
        } else if (hidden(page)) hide(dialog)
    }

    private fun flags(window: Window, which: Int, on: Boolean) {
        val view = window.decorView
        view.systemUiVisibility = if (on) view.systemUiVisibility or which else view.systemUiVisibility and which.inv()
    }
}
