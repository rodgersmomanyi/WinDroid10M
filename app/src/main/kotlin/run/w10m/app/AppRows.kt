package run.w10m.app

import android.annotation.SuppressLint
import android.content.Context
import android.view.View
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.ImageView
import android.widget.LinearLayout
import java.util.concurrent.Executors

/** The phone's apps, one below the other, each with its icon as Android has it. [more] adds to the row of an app, and says what a tap does. */
@SuppressLint("ViewConstructor")
class AppRows(context: Context, private val look: Look, private val more: LinearLayout.(AndroidApps.PhoneApp) -> Unit) : LinearLayout(context) {
    private var rows = emptyList<Pair<AndroidApps.PhoneApp, View>>()
    private var icons = Executors.newSingleThreadExecutor()

    /** Only those are to be seen that have this in their names. */
    var words = ""
        set(to) {
            field = to.trim()
            rows.forEach(::filter)
        }

    init {
        orientation = VERTICAL
    }

    val shown get() = rows.filter { it.second.visibility == VISIBLE }.map { it.first }

    fun show(apps: List<AndroidApps.PhoneApp>) {
        icons.shutdownNow()
        icons = Executors.newSingleThreadExecutor()
        removeAllViews()
        rows = apps.map { it to row(it) }
        rows.forEach { (_, row) -> addView(row, look.full(0)) }
        rows.forEach(::filter)
    }

    private fun filter(row: Pair<AndroidApps.PhoneApp, View>) = row.second.run {
        visibility = if (words.isEmpty() || row.first.name.contains(words, ignoreCase = true)) VISIBLE else GONE
    }

    private fun row(app: AndroidApps.PhoneApp) = look.row().apply {
        minimumHeight = look.epx(48)
        val icon = ImageView(context)
        addView(icon, LayoutParams(look.epx(32), look.epx(32)))
        addView(look.text().apply {
            text = app.name
            maxLines = 2
        }, LayoutParams(0, WRAP_CONTENT, 1f).apply {
            marginStart = look.epx(12)
            marginEnd = look.epx(8)
        })
        more(app)
        // An icon can be megabytes large before it is drawn, and there may be hundreds: only small pictures of them are kept.
        icons.execute {
            val picture = runCatching { AppIcon.asItIs(app.info.getIcon(0), look.epx(32)) }.getOrNull() ?: return@execute
            post { icon.setImageBitmap(picture) }
        }
    }

    override fun onDetachedFromWindow() {
        super.onDetachedFromWindow()
        icons.shutdownNow()
    }
}
