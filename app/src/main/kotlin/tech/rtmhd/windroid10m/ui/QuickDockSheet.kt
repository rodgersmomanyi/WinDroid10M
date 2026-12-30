package tech.rtmhd.windroid10m.ui

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowInsets
import android.widget.FrameLayout
import android.widget.GridLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import run.w10m.app.Colors
import tech.rtmhd.windroid10m.web.WebAppCatalog
import tech.rtmhd.windroid10m.web.WebAppSpec

/**
 * Windows 10 Mobile Metro-styled Quick Dock drawer overlay.
 * Accessible before and during Windows 10 Mobile sessions to launch Chromium 159,
 * YouTube, TikTok, Instagram, WhatsApp, custom WebApps, App Store+, and utilities.
 */
class QuickDockSheet(
    context: Context,
    private val onLaunchApp: (WebAppSpec) -> Unit,
    private val onOpenStore: () -> Unit,
    private val onSyncClipboard: () -> Unit,
    private val onTogglePortal: () -> Unit,
    private val onOpenInstaller: () -> Unit,
    private val onOpenSettings: () -> Unit,
    private val onBackToWindows: () -> Unit,
) : FrameLayout(context) {

    private val panel: LinearLayout
    private val tileGrid: GridLayout
    private val headerTitle: TextView
    private val engineBadge: TextView
    private val utilStrip: LinearLayout

    init {
        setBackgroundColor(0xC8000000.toInt())
        visibility = View.GONE
        isClickable = true
        setOnClickListener { hide() }

        panel = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            isClickable = true
            val pad = dp(16)
            setPadding(pad, dp(22), pad, dp(18))
        }

        val headerRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val titleCol = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
        }
        headerTitle = TextView(context).apply {
            text = "WinDroid10M"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 22f)
            typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
        }
        engineBadge = TextView(context).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            alpha = 0.72f
        }
        titleCol.addView(headerTitle)
        titleCol.addView(engineBadge)
        headerRow.addView(titleCol, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))

        val closeBtn = TextView(context).apply {
            text = "✕"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18f)
            gravity = Gravity.CENTER
            val sz = dp(40)
            layoutParams = LinearLayout.LayoutParams(sz, sz)
            setOnClickListener { hide() }
        }
        headerRow.addView(closeBtn)
        panel.addView(headerRow, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            bottomMargin = dp(12)
        })

        val scroll = ScrollView(context).apply { isVerticalScrollBarEnabled = false }
        tileGrid = GridLayout(context).apply {
            columnCount = 3
            useDefaultMargins = false
        }
        scroll.addView(tileGrid, FrameLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))
        panel.addView(scroll, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))

        utilStrip = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        panel.addView(utilStrip, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(12)
        })

        val winBtn = TextView(context).apply {
            text = "⊞  Back to Windows 10 Mobile"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(12), dp(12), dp(12))
            setOnClickListener {
                hide()
                onBackToWindows()
            }
        }
        panel.addView(winBtn, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(10)
        })

        addView(panel, LayoutParams(MATCH_PARENT, MATCH_PARENT))
        setOnApplyWindowInsetsListener { _, insets ->
            val top = insets.getInsets(WindowInsets.Type.statusBars() or WindowInsets.Type.displayCutout()).top
            val bottom = insets.getInsets(WindowInsets.Type.navigationBars()).bottom
            val pad = dp(16)
            panel.setPadding(pad, top + dp(10), pad, bottom + dp(14))
            insets
        }
        refresh(winBtn)
    }

    fun show() {
        val winBtn = panel.getChildAt(panel.childCount - 1) as TextView
        refresh(winBtn)
        visibility = View.VISIBLE
        bringToFront()
        requestApplyInsets()
        alpha = 0f
        animate().alpha(1f).setDuration(140).start()
    }

    fun hide() {
        if (visibility != View.VISIBLE) return
        animate().alpha(0f).setDuration(120).withEndAction {
            visibility = View.GONE
            alpha = 1f
        }.start()
    }

    val isShowing: Boolean get() = visibility == View.VISIBLE

    private fun refresh(winBtn: TextView) {
        val c = Colors.of(context)
        val bg = if (c.light) 0xF5F2F2F2.toInt() else 0xF5121212.toInt()
        val fg = if (c.light) Color.BLACK else Color.WHITE
        val mutedBg = if (c.light) 0xFFE0E0E0.toInt() else 0xFF232323.toInt()
        panel.background = ColorDrawable(bg)
        headerTitle.setTextColor(fg)
        engineBadge.setTextColor(fg)
        engineBadge.text = "Chromium ${WebAppCatalog.chromiumMajor(context)} · Instant WebApps"
        winBtn.background = ColorDrawable(c.accent or (0xFF shl 24))

        tileGrid.removeAllViews()
        val apps = WebAppCatalog.pinned(context)
        val cols = 3
        val screenW = resources.displayMetrics.widthPixels
        val tileGap = dp(8)
        val tileW = ((screenW - dp(32) - tileGap * (cols - 1)) / cols).coerceAtLeast(dp(86))
        val tileH = dp(92)

        for (spec in apps) {
            val tile = buildTile(spec, tileW, tileH)
            tileGrid.addView(tile, GridLayout.LayoutParams().apply {
                width = tileW
                height = tileH
                setMargins(0, 0, tileGap, tileGap)
            })
        }

        // Add App Store+ tile directly in grid
        val storeSpec = WebAppSpec(
            id = "__store__",
            title = "App Store+",
            url = "",
            accentColor = c.accent or (0xFF shl 24),
            category = "Store",
            glyph = "⊞",
        )
        tileGrid.addView(
            buildTile(storeSpec, tileW, tileH) {
                hide()
                onOpenStore()
            },
            GridLayout.LayoutParams().apply {
                width = tileW
                height = tileH
                setMargins(0, 0, tileGap, tileGap)
            },
        )

        utilStrip.removeAllViews()
        val utils = listOf(
            "Clip Sync" to onSyncClipboard,
            "Portal :8080" to onTogglePortal,
            "Install APPX" to onOpenInstaller,
            "Settings" to onOpenSettings,
        )
        for ((label, action) in utils) {
            val btn = TextView(context).apply {
                text = label
                setTextColor(fg)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                gravity = Gravity.CENTER
                background = GradientDrawable().apply {
                    setColor(mutedBg)
                    cornerRadius = dp(2).toFloat()
                }
                setPadding(dp(4), dp(10), dp(4), dp(10))
                setOnClickListener {
                    hide()
                    action()
                }
            }
            utilStrip.addView(btn, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f).apply {
                marginEnd = dp(6)
            })
        }
    }

    private fun buildTile(
        spec: WebAppSpec,
        w: Int,
        h: Int,
        customClick: (() -> Unit)? = null,
    ): FrameLayout {
        val tile = FrameLayout(context).apply {
            background = ColorDrawable(spec.accentColor or (0xFF shl 24))
            isClickable = true
            isFocusable = true
            setOnClickListener {
                if (customClick != null) customClick()
                else {
                    hide()
                    onLaunchApp(spec)
                }
            }
        }
        val glyph = TextView(context).apply {
            text = spec.glyph
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, if (spec.glyph.length > 1) 22f else 30f)
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
            gravity = Gravity.CENTER
        }
        tile.addView(glyph, LayoutParams(MATCH_PARENT, h - dp(24), Gravity.TOP))

        val label = TextView(context).apply {
            text = spec.title
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            maxLines = 1
            val p = dp(8)
            setPadding(p, 0, p, dp(6))
        }
        tile.addView(label, LayoutParams(MATCH_PARENT, WRAP_CONTENT, Gravity.BOTTOM))
        return tile
    }

    private fun dp(n: Int): Int = (n * resources.displayMetrics.density).toInt()
}
