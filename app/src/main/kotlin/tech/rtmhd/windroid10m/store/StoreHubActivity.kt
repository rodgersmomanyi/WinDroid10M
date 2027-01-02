package tech.rtmhd.windroid10m.store

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowInsets
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import run.w10m.app.Colors
import run.w10m.app.FilesActivity
import run.w10m.app.InstallActivity
import run.w10m.app.MainActivity
import run.w10m.app.Windows
import tech.rtmhd.windroid10m.web.WebAppCatalog
import tech.rtmhd.windroid10m.web.WebAppSpec
import tech.rtmhd.windroid10m.web.WebAppTilePinner
import java.io.File

/**
 * Native Windows 10 Mobile Metro-themed WinDroid10M App Store+.
 *  - WebApps tab: search/filter 20+ modern Chromium web apps, launch or pin to W10M Start.
 *  - Custom PWA tab: add any URL + Name + Desktop/Mobile UA and pin as a W10M Start tile.
 *  - W10M Packages tab: pick local .appx/.appxbundle/.xap/.msix/.zip or inspect Downloads.
 */
class StoreHubActivity : Activity() {
    companion object {
        const val EXTRA_QUERY = "store_query"
    }

    private enum class Tab(val label: String) {
        WEBAPPS("WEB APPS"),
        CUSTOM("CUSTOM PWA"),
        PACKAGES("W10M PACKAGES"),
    }

    private var activeTab = Tab.WEBAPPS
    private lateinit var contentArea: LinearLayout
    private val tabButtons = mutableMapOf<Tab, TextView>()
    private var initialQuery = ""

    private var colors = Colors(false, 0xFF0078D7.toInt())
    private val fg get() = if (colors.light) Color.BLACK else Color.WHITE
    private val bg get() = if (colors.light) Color.WHITE else Color.BLACK
    private val cardBg get() = if (colors.light) 0xFFEDEDED.toInt() else 0xFF1E1E1E.toInt()
    private val accent get() = colors.accent or (0xFF shl 24)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        colors = Colors.of(this)
        initialQuery = intent?.getStringExtra(EXTRA_QUERY).orEmpty()

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(bg)
        }

        // Header
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(if (colors.light) 0xFFF2F2F2.toInt() else 0xFF141414.toInt())
            val p = dp(16)
            setPadding(p, dp(20), p, dp(12))
        }
        val titleCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        titleCol.addView(TextView(this).apply {
            text = "App Store+"
            setTextColor(fg)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 24f)
            typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
        })
        titleCol.addView(TextView(this).apply {
            text = "Chromium ${WebAppCatalog.chromiumMajor(this@StoreHubActivity)} WebApps & W10M Packages"
            setTextColor(fg)
            alpha = 0.65f
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
        })
        header.addView(titleCol, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        header.addView(TextView(this).apply {
            text = "Back"
            setTextColor(accent)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setPadding(dp(12), dp(8), dp(4), dp(8))
            setOnClickListener { finish() }
        })
        root.addView(header)

        // Tab bar
        val tabBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setBackgroundColor(if (colors.light) 0xFFE6E6E6.toInt() else 0xFF1B1B1B.toInt())
        }
        for (t in Tab.entries) {
            val tv = TextView(this).apply {
                text = t.label
                gravity = Gravity.CENTER
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setPadding(dp(8), dp(12), dp(8), dp(12))
                setOnClickListener {
                    activeTab = t
                    renderTab()
                }
            }
            tabButtons[t] = tv
            tabBar.addView(tv, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        }
        root.addView(tabBar)

        val scroll = ScrollView(this)
        contentArea = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            val p = dp(14)
            setPadding(p, p, p, dp(28))
        }
        scroll.addView(contentArea, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))
        root.addView(scroll, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))
        root.setOnApplyWindowInsetsListener { v, insets ->
            val top = run.w10m.app.Bars.above(insets)
            val cutout = run.w10m.app.Bars.camera(insets)
            val bottom = maxOf(run.w10m.app.Bars.below(v, insets), run.w10m.app.Bars.keyboard(v, insets))
            header.setPadding(dp(16), maxOf(top, cutout) + dp(12), dp(16), dp(12))
            scroll.setPadding(0, 0, 0, bottom)
            insets
        }

        setContentView(root)
        root.requestApplyInsets()
        renderTab()
    }

    private fun renderTab() {
        for ((t, tv) in tabButtons) {
            val active = t == activeTab
            tv.setTextColor(if (active) Color.WHITE else fg)
            tv.background = ColorDrawable(if (active) accent else Color.TRANSPARENT)
        }
        contentArea.removeAllViews()
        when (activeTab) {
            Tab.WEBAPPS -> renderWebApps()
            Tab.CUSTOM -> renderCustomPwa()
            Tab.PACKAGES -> renderPackages()
        }
    }

    private fun renderWebApps() {
        val search = EditText(this).apply {
            hint = "Search YouTube, TikTok, Instagram, ChatGPT…"
            setHintTextColor(if (colors.light) 0xFF666666.toInt() else 0xFF888888.toInt())
            setTextColor(fg)
            setSingleLine(true)
            setText(initialQuery)
            background = ColorDrawable(cardBg)
            val p = dp(12)
            setPadding(p, dp(10), p, dp(10))
        }
        val listWrap = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        fun populate(q: String) {
            listWrap.removeAllViews()
            val query = q.trim().lowercase()
            val apps = WebAppCatalog.all(this@StoreHubActivity).filter {
                query.isEmpty() || it.title.lowercase().contains(query) ||
                    it.category.lowercase().contains(query) || it.url.lowercase().contains(query)
            }
            if (apps.isEmpty()) {
                listWrap.addView(TextView(this@StoreHubActivity).apply {
                    text = "No matching apps. Try the CUSTOM PWA tab to add any website."
                    setTextColor(fg)
                    alpha = 0.7f
                    setPadding(0, dp(16), 0, 0)
                })
                return
            }
            for (spec in apps) {
                listWrap.addView(buildAppCard(spec), LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
                    topMargin = dp(8)
                })
            }
        }

        val goRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        goRow.addView(search, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        goRow.addView(Button(this).apply {
            text = "Filter"
            setTextColor(Color.WHITE)
            background = ColorDrawable(accent)
            setOnClickListener {
                initialQuery = search.text.toString()
                populate(initialQuery)
            }
        }, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply {
            marginStart = dp(8)
        })
        contentArea.addView(goRow)
        contentArea.addView(listWrap, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(6)
        })
        populate(initialQuery)
    }

    private fun buildAppCard(spec: WebAppSpec): LinearLayout {
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = ColorDrawable(cardBg)
            val p = dp(10)
            setPadding(p, p, p, p)
        }
        val icon = TextView(this).apply {
            text = spec.glyph
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, if (spec.glyph.length > 1) 16f else 22f)
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
            gravity = Gravity.CENTER
            background = ColorDrawable(spec.accentColor or (0xFF shl 24))
        }
        card.addView(icon, LinearLayout.LayoutParams(dp(48), dp(48)))

        val info = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(12), 0, dp(8), 0)
        }
        info.addView(TextView(this).apply {
            text = spec.title
            setTextColor(fg)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        })
        info.addView(TextView(this).apply {
            text = "${spec.category}${if (spec.desktopUa) " · Desktop UA" else ""}${if (spec.isCustom) " · Custom" else ""}"
            setTextColor(fg)
            alpha = 0.65f
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
        })
        card.addView(info, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))

        val pinBtn = TextView(this).apply {
            text = "Pin"
            setTextColor(fg)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            background = ColorDrawable(if (colors.light) 0xFFD0D0D0.toInt() else 0xFF333333.toInt())
            setPadding(dp(10), dp(8), dp(10), dp(8))
            setOnClickListener {
                val res = WebAppTilePinner.pin(this@StoreHubActivity, spec)
                val msg = when (res) {
                    is WebAppTilePinner.PinResult.Queued ->
                        if (res.windowsRunning) "Pinning ${spec.title} to W10M Start…"
                        else "Queued ${spec.title} tile — start W10M to install."
                    is WebAppTilePinner.PinResult.SavedOnly -> res.reason
                }
                Toast.makeText(this@StoreHubActivity, msg, Toast.LENGTH_LONG).show()
            }
        }
        card.addView(pinBtn, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply {
            marginEnd = dp(6)
        })

        val openBtn = TextView(this).apply {
            text = "Open"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            background = ColorDrawable(accent)
            setPadding(dp(12), dp(8), dp(12), dp(8))
            setOnClickListener {
                startActivity(
                    Intent(this@StoreHubActivity, MainActivity::class.java)
                        .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
                        .putExtra(MainActivity.EXTRA_OPEN_WEBAPP, spec.id)
                        .putExtra(MainActivity.EXTRA_OPEN_URL, spec.url),
                )
                finish()
            }
        }
        card.addView(openBtn)
        return card
    }

    private fun renderCustomPwa() {
        val desc = TextView(this).apply {
            text = "Add any website to the Quick Dock and optionally pin it as a real Windows 10 Mobile Start Screen Live Tile."
            setTextColor(fg)
            alpha = 0.8f
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
        }
        contentArea.addView(desc)

        val nameInput = EditText(this).apply {
            hint = "App Name (e.g. BBC News)"
            setHintTextColor(0xFF888888.toInt())
            setTextColor(fg)
            setSingleLine(true)
            background = ColorDrawable(cardBg)
            setPadding(dp(12), dp(12), dp(12), dp(12))
        }
        val urlInput = EditText(this).apply {
            hint = "https://example.com"
            setHintTextColor(0xFF888888.toInt())
            setTextColor(fg)
            setSingleLine(true)
            background = ColorDrawable(cardBg)
            setPadding(dp(12), dp(12), dp(12), dp(12))
        }
        val desktopCb = CheckBox(this).apply {
            text = "Use Desktop Chromium User-Agent"
            setTextColor(fg)
        }
        val submitBtn = Button(this).apply {
            text = "Add & Pin to W10M Start"
            setTextColor(Color.WHITE)
            background = ColorDrawable(accent)
            setOnClickListener {
                val title = nameInput.text.toString().trim()
                var url = urlInput.text.toString().trim()
                if (title.isEmpty() || url.isEmpty()) {
                    Toast.makeText(this@StoreHubActivity, "Enter both a name and URL", Toast.LENGTH_SHORT).show()
                    return@setOnClickListener
                }
                if (!url.startsWith("http://", true) && !url.startsWith("https://", true)) {
                    url = "https://$url"
                }
                val spec = WebAppSpec(
                    id = "custom-${WebAppCatalog.slugify(title)}",
                    title = title,
                    url = url,
                    accentColor = accent,
                    category = "Custom",
                    glyph = title.take(1).uppercase(),
                    desktopUa = desktopCb.isChecked,
                    pinnedByDefault = true,
                    isCustom = true,
                )
                val res = WebAppTilePinner.pin(this@StoreHubActivity, spec)
                val msg = when (res) {
                    is WebAppTilePinner.PinResult.Queued ->
                        if (res.windowsRunning) "Added $title & queued W10M Start tile!"
                        else "Added $title to dock; W10M tile queued for next boot."
                    is WebAppTilePinner.PinResult.SavedOnly -> res.reason
                }
                Toast.makeText(this@StoreHubActivity, msg, Toast.LENGTH_LONG).show()
                nameInput.setText("")
                urlInput.setText("")
                desktopCb.isChecked = false
            }
        }

        for (v in listOf(nameInput, urlInput, desktopCb, submitBtn)) {
            contentArea.addView(v, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
                topMargin = dp(12)
            })
        }
    }

    private fun renderPackages() {
        // Featured native W10M apps (downloaded fresh on-device, never bundled in APK)
        contentArea.addView(sectionHeader("Featured Native W10M Apps (1-Tap Install)"))
        contentArea.addView(
            buildFeaturedCard(
                glyph = "G",
                glyphBg = 0xFFFF7139.toInt(),
                title = "Gecko 155 (Firefox Engine)",
                subtitle = "Native ARM W10M browser · Self-contained C++ runtime (~105 MB) · Computershik73/gecko-w10m",
                actionLabel = "Install",
                onAction = { statusTv, actionBtn ->
                    actionBtn.isEnabled = false
                    NativeAppProvisioner.installGecko155(this) { msg, busy ->
                        if (isDestroyed || isFinishing) return@installGecko155
                        statusTv.visibility = View.VISIBLE
                        statusTv.text = msg
                        actionBtn.isEnabled = !busy
                    }
                },
            ),
            LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply { topMargin = dp(6) },
        )
        contentArea.addView(
            buildFeaturedCard(
                glyph = "V",
                glyphBg = 0xFF0078D7.toInt(),
                title = "Venetium (Chromium 150)",
                subtitle = "Native ARM W10M Chromium · ~122 MB · Computershik73/venetium-w10m",
                actionLabel = "Install",
                onAction = { statusTv, actionBtn ->
                    actionBtn.isEnabled = false
                    NativeAppProvisioner.installVenetium(this) { msg, busy ->
                        if (isDestroyed || isFinishing) return@installVenetium
                        statusTv.visibility = View.VISIBLE
                        statusTv.text = msg
                        actionBtn.isEnabled = !busy
                    }
                },
            ),
            LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply { topMargin = dp(8) },
        )
        contentArea.addView(
            buildFeaturedCard(
                glyph = "🛍",
                glyphBg = 0xFF6B21A8.toInt(),
                title = "Live Store (One Live)",
                subtitle = "Community W10M app store (~17 MB) · Auto-installs .NET Native 1.7 ARM deps",
                actionLabel = "Install",
                secondaryLabel = "Open Web Store",
                onSecondary = {
                    startActivity(
                        Intent(this@StoreHubActivity, MainActivity::class.java)
                            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
                            .putExtra(MainActivity.EXTRA_OPEN_WEBAPP, "livestore")
                            .putExtra(MainActivity.EXTRA_OPEN_URL, "https://store.live.net.co/"),
                    )
                    finish()
                },
                onAction = { statusTv, actionBtn ->
                    actionBtn.isEnabled = false
                    NativeAppProvisioner.installLiveStore(this) { msg, busy ->
                        if (isDestroyed || isFinishing) return@installLiveStore
                        statusTv.visibility = View.VISIBLE
                        statusTv.text = msg
                        actionBtn.isEnabled = !busy
                    }
                },
            ),
            LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply { topMargin = dp(8) },
        )

        val pickBtn = Button(this).apply {
            text = "Install Local .APPX / .XAP / .MSIX / .ZIP"
            setTextColor(Color.WHITE)
            background = ColorDrawable(accent)
            setOnClickListener {
                startActivity(Intent(this@StoreHubActivity, InstallActivity::class.java))
            }
        }
        val filesBtn = Button(this).apply {
            text = "Open Windows File Transfer"
            setTextColor(fg)
            background = ColorDrawable(cardBg)
            setOnClickListener {
                startActivity(Intent(this@StoreHubActivity, FilesActivity::class.java))
            }
        }
        contentArea.addView(pickBtn, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(14)
        })
        contentArea.addView(filesBtn, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(10)
        })

        // Community repositories quick links (opened in Chromium)
        contentArea.addView(sectionHeader("W10M Community Sources"))
        val links = listOf(
            "Live Store (One Live)" to "https://store.live.net.co/",
            "Venetium W10M Releases (Chromium 150)" to "https://github.com/Computershik73/venetium-w10m/releases",
            "Gecko W10M Releases (Firefox 155)" to "https://github.com/Computershik73/gecko-w10m/releases",
            "Windows Universal Tool (WUT)" to "https://github.com/basharast/wut/releases",
            "W10M Group Releases (GitHub)" to "https://github.com/W10M-Group",
            "WindySha / WinDroid Releases" to "https://github.com/WindySha/WinDroid/releases",
            "WinDroid10M Releases" to "https://github.com/rodgersmomanyi/WinDroid10M/releases",
        )
        for ((label, url) in links) {
            val row = TextView(this).apply {
                text = "$label\n$url"
                setTextColor(fg)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                background = ColorDrawable(cardBg)
                val p = dp(12)
                setPadding(p, p, p, p)
                setOnClickListener {
                    startActivity(
                        Intent(this@StoreHubActivity, MainActivity::class.java)
                            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
                            .putExtra(MainActivity.EXTRA_OPEN_WEBAPP, "chromium")
                            .putExtra(MainActivity.EXTRA_OPEN_URL, url),
                    )
                    finish()
                }
            }
            contentArea.addView(row, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
                topMargin = dp(8)
            })
        }

        // Downloads folder listing
        contentArea.addView(sectionHeader("C:\\Data\\Users\\Public\\Downloads"))
        val dlDir = File(Windows(this).drive, "Data/Users/Public/Downloads")
        val pkgs = dlDir.listFiles()?.filter {
            it.isFile && it.extension.lowercase() in setOf("appx", "appxbundle", "msix", "msixbundle", "xap", "cer", "zip")
        }?.sortedByDescending { it.lastModified() }.orEmpty()

        if (pkgs.isEmpty()) {
            contentArea.addView(TextView(this).apply {
                text = "No installers in Downloads yet. Download any .appx/.xap in Chromium and tap to install."
                setTextColor(fg)
                alpha = 0.7f
                setPadding(0, dp(6), 0, 0)
            })
        } else {
            for (f in pkgs) {
                val row = TextView(this).apply {
                    text = "${f.name}  (${f.length() / 1024} KB)"
                    setTextColor(fg)
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
                    background = ColorDrawable(cardBg)
                    val p = dp(12)
                    setPadding(p, p, p, p)
                    setOnClickListener {
                        startActivity(
                            Intent(this@StoreHubActivity, InstallActivity::class.java)
                                .setAction(Intent.ACTION_VIEW)
                                .setData(Uri.fromFile(f)),
                        )
                    }
                }
                contentArea.addView(row, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
                    topMargin = dp(6)
                })
            }
        }
    }

    private fun buildFeaturedCard(
        glyph: String,
        glyphBg: Int,
        title: String,
        subtitle: String,
        actionLabel: String,
        secondaryLabel: String? = null,
        onSecondary: (() -> Unit)? = null,
        onAction: (statusTv: TextView, actionBtn: TextView) -> Unit,
    ): LinearLayout {
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = ColorDrawable(cardBg)
            val p = dp(12)
            setPadding(p, p, p, p)
        }
        val topRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val icon = TextView(this).apply {
            text = glyph
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
            gravity = Gravity.CENTER
            background = ColorDrawable(glyphBg)
        }
        topRow.addView(icon, LinearLayout.LayoutParams(dp(44), dp(44)))

        val info = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(12), 0, dp(4), 0)
        }
        info.addView(TextView(this).apply {
            text = title
            setTextColor(fg)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        })
        info.addView(TextView(this).apply {
            text = subtitle
            setTextColor(fg)
            alpha = 0.72f
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
        })
        topRow.addView(info, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        card.addView(topRow)

        val statusTv = TextView(this).apply {
            setTextColor(accent)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            visibility = View.GONE
            setPadding(0, dp(8), 0, 0)
        }
        card.addView(statusTv)

        val btnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.END
            setPadding(0, dp(10), 0, 0)
        }
        if (secondaryLabel != null && onSecondary != null) {
            btnRow.addView(TextView(this).apply {
                text = secondaryLabel
                setTextColor(fg)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                background = ColorDrawable(if (colors.light) 0xFFD0D0D0.toInt() else 0xFF333333.toInt())
                setPadding(dp(12), dp(8), dp(12), dp(8))
                setOnClickListener { onSecondary() }
            }, LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT).apply {
                marginEnd = dp(8)
            })
        }
        val actionBtn = TextView(this).apply {
            text = actionLabel
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            background = ColorDrawable(accent)
            setPadding(dp(14), dp(8), dp(14), dp(8))
        }
        actionBtn.setOnClickListener { onAction(statusTv, actionBtn) }
        btnRow.addView(actionBtn)
        card.addView(btnRow)
        return card
    }

    private fun sectionHeader(label: String): TextView = TextView(this).apply {
        text = label
        setTextColor(accent)
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        setPadding(0, dp(18), 0, dp(4))
    }

    private fun dp(n: Int): Int = (n * resources.displayMetrics.density).toInt()
}
