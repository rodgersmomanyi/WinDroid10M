package run.w10m.app

import android.app.Activity
import android.app.Dialog
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowManager
import android.view.animation.PathInterpolator
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView

/**
 * A question as Windows asks one: across the whole width, in the middle, with the page behind it faded. [no] null: there is
 * nothing to decide, only to read. [refused] is also what Back means; a tap beside it means nothing, as in Windows.
 */
class Ask(
    private val activity: Activity,
    private val title: CharSequence?,
    private val message: CharSequence,
    private val yes: Int = android.R.string.ok,
    private val no: Int? = android.R.string.cancel,
    private val refused: () -> Unit = {},
    private val act: () -> Unit = {},
) : Dialog(activity, R.style.Ask) {
    private val look = Look(activity)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val first = look.button(yes) {
            dismiss()
            act()
        }
        val second = look.button(no ?: yes) { cancel() }
        if (no == null) second.visibility = TextView.GONE
        val box = askBox(look) {
            if (title != null) addView(look.heading(title), look.full(0))
            addView(look.scroll(look.text().apply { text = message }).apply { isFillViewport = false }, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, 1f).apply { topMargin = look.epx(if (title != null) 12 else 4) })
            addView(look.pair(first, second), look.full(24))
        }
        presentAskDialog(this, activity, look, box)
        setOnCancelListener { refused() }
    }
}

/** A Windows 10 Mobile accent-bordered list of choices (e.g. file actions or sort order). */
class AskChoice(
    private val activity: Activity,
    private val title: CharSequence,
    private val subtitle: CharSequence? = null,
    private val actions: List<Pair<CharSequence, () -> Unit>>,
) : Dialog(activity, R.style.Ask) {
    private val look = Look(activity)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val items = look.column().apply {
            for ((label, onTap) in actions) {
                addView(look.text(15f, look.fore).apply {
                    text = label
                    gravity = Gravity.CENTER_VERTICAL
                    minimumHeight = look.epx(44)
                    setPadding(look.epx(8), look.epx(8), look.epx(8), look.epx(8))
                    background = look.pressed()
                    setOnClickListener {
                        dismiss()
                        onTap()
                    }
                }, look.full(0))
            }
        }
        val close = look.button(android.R.string.cancel) { cancel() }
        val hidden = look.button().apply { visibility = View.GONE }
        val box = askBox(look) {
            addView(look.heading(title).apply {
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.MIDDLE
            }, look.full(0))
            if (!subtitle.isNullOrBlank()) {
                addView(look.text(13f, look.soft).apply {
                    text = subtitle
                    maxLines = 2
                    ellipsize = TextUtils.TruncateAt.END
                }, look.full(4))
            }
            addView(look.scroll(items).apply { isFillViewport = false }, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, 1f).apply { topMargin = look.epx(12) })
            addView(look.pair(close, hidden), look.full(16))
        }
        presentAskDialog(this, activity, look, box, dismissOutside = true)
    }
}

/** A Windows 10 Mobile accent-bordered text input dialog (e.g. New Folder or Rename). */
class AskText(
    private val activity: Activity,
    private val title: CharSequence,
    private val hint: CharSequence = "",
    private val initial: String = "",
    private val yes: Int = android.R.string.ok,
    private val act: (String) -> Unit,
) : Dialog(activity, R.style.Ask) {
    private val look = Look(activity)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val like = look.text()
        val input = EditText(activity).apply {
            setText(initial)
            setHint(hint)
            setTextColor(look.fore)
            setHintTextColor(look.soft)
            setTextSize(TypedValue.COMPLEX_UNIT_PX, like.textSize)
            typeface = like.typeface
            isSingleLine = true
            background = GradientDrawable().apply {
                setColor(look.back)
                setStroke(look.epx(2), look.colors.accent)
            }
            setPadding(look.epx(10), look.epx(8), look.epx(10), look.epx(8))
            if (initial.isNotEmpty()) setSelection(initial.length)
        }
        val ok = look.button(yes) {
            val value = input.text.toString().trim()
            dismiss()
            act(value)
        }
        val cancel = look.button(android.R.string.cancel) { cancel() }
        val box = askBox(look) {
            addView(look.heading(title), look.full(0))
            addView(input, look.full(14))
            addView(look.pair(ok, cancel), look.full(20))
        }
        presentAskDialog(this, activity, look, box)
        window?.run { setSoftInputMode(attributes.softInputMode or WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE) } // and what Bars.under has set
        input.requestFocus()
    }
}

private fun askBox(look: Look, fill: LinearLayout.() -> Unit) = look.column().apply {
    background = GradientDrawable().apply {
        setColor(look.dialog)
        setStroke(look.epx(1), look.colors.accent)
    }
    isClickable = true
    setPadding(look.epx(25), look.epx(24), look.epx(25), look.epx(25))
    fill()
}

private fun presentAskDialog(dialog: Dialog, activity: Activity, look: Look, box: View, dismissOutside: Boolean = false) {
    val window = dialog.window ?: return
    window.setLayout(MATCH_PARENT, MATCH_PARENT)
    window.setBackgroundDrawable(ColorDrawable(look.back and 0xFFFFFF or (0x99 shl 24)))
    Bars.under(window)
    window.statusBarColor = Color.TRANSPARENT
    window.navigationBarColor = Color.TRANSPARENT

    dialog.setContentView(FrameLayout(activity).apply {
        if (dismissOutside) setOnClickListener { dialog.cancel() }
        setOnApplyWindowInsetsListener { v, insets ->
            v.setPadding(0, maxOf(Bars.above(insets), Bars.camera(insets)), 0, maxOf(Bars.below(v, insets), Bars.keyboard(v, insets)))
            insets
        }
        addView(box, FrameLayout.LayoutParams(look.wide, WRAP_CONTENT, Gravity.CENTER)) // as wide as Windows' screen
    })

    // The bars that the page has hidden stay hidden, and those that are there keep their colour.
    Bars.dress(window, look.colors.light)
    Bars.hideAs(activity.window, window)

    box.alpha = 0f
    box.scaleX = 1.05f
    box.scaleY = 1.05f
    box.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(250).setInterpolator(PathInterpolator(0f, 0f, 0f, 1f))
}
