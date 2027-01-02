package run.w10m.app

import android.app.Activity
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.os.Bundle
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.LinearLayout
import kotlin.concurrent.thread

/**
 * All of the phone's Android apps while Windows is off, starts or has failed. Whoever has made Windows the home screen has no other list of
 * them, and must get to Android's settings and to the telephone then too.
 */
class AppsActivity : Activity() {
    private lateinit var look: Look
    private lateinit var find: FindBox
    private lateinit var rows: AppRows

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        look = Look(this)
        window.setBackgroundDrawable(ColorDrawable(Color.BLACK))
        val session = Session.get(this)
        rows = AppRows(this, look) { app ->
            setPadding(look.epx(12), look.epx(4), look.epx(12), look.epx(4))
            background = look.pressed()
            setOnClickListener { session.androidApps.open(this@AppsActivity, app.info.componentName) }
        }
        find = FindBox(this, look, R.string.android_apps_find, { rows.words = it }, { rows.shown.firstOrNull()?.let { app -> session.androidApps.open(this, app.info.componentName) } })
        val body = look.column().apply {
            setBackgroundColor(look.chrome)
            addView(look.text(face = Look.Face.SEMIBOLD).apply {
                setText(R.string.android_apps)
                asHeading()
            }, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply {
                topMargin = look.epx(14)
                marginStart = look.epx(12)
            })
            addView(find, look.full(14).apply {
                marginStart = look.epx(12)
                marginEnd = look.epx(12)
            })
            addView(look.scroll(rows.apply { setPadding(0, look.epx(8), 0, look.epx(24)) }), LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))
        }
        Stage(this, look, body, ::finish, ::windows, { find.write() }).apply {
            open()
            if (savedInstanceState == null) arrive()
        }
    }

    override fun onResume() {
        super.onResume()
        if (look.old()) return recreate()
        thread {
            val apps = Session.get(this).androidApps.phoneApps()
            runOnUiThread { if (!isDestroyed) show(apps) }
        }
    }

    private var shown = emptyList<String>()

    /** Again only when there are others, or the place in the list would be lost. */
    private fun show(apps: List<AndroidApps.PhoneApp>) {
        val names = apps.map { it.key + it.name }
        if (names == shown) return
        shown = names
        rows.show(apps)
    }

    private fun windows() {
        startActivity(Home.windows(this))
        finish()
    }

    override fun finish() {
        super.finish()
        atOnce()
    }
}
