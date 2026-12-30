package tech.rtmhd.windroid10m.web

import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.pm.ActivityInfo
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowInsets
import android.view.inputmethod.EditorInfo
import android.webkit.CookieManager
import android.webkit.GeolocationPermissions
import android.webkit.PermissionRequest
import android.webkit.URLUtil
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import run.w10m.app.Colors
import run.w10m.app.InstallActivity
import run.w10m.app.Windows
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors

/**
 * In-window multi-instance Chromium engine mounted over MainActivity.
 * Keeps up to 6 live WebView sessions (e.g. YouTube, TikTok, Instagram, WhatsApp, Chromium tabs)
 * running seamlessly alongside Windows 10 Mobile.
 */
class ChromiumDockOverlay(
    private val activity: Activity,
    private val onRequestFileChooser: (ValueCallback<Array<Uri>>) -> Unit,
    private val onRequestMediaPermissions: (PermissionRequest) -> Unit,
    private val onRequestGeolocation: (String, GeolocationPermissions.Callback) -> Unit,
    private val onOpenStore: () -> Unit,
    private val onMinimizedToWindows: () -> Unit,
    private val onCoherenceChanged: () -> Unit = {},
) : FrameLayout(activity) {

    private class LiveSession(
        val key: String,
        val spec: WebAppSpec,
        val incognito: Boolean,
        val webView: WebView,
        var title: String,
        var currentUrl: String,
        var desktopMode: Boolean,
        var lastUsedMs: Long,
    )

    companion object {
        private const val MAX_SESSIONS = 6
        private val APP_SCHEME_TRAPS = setOf(
            "tiktok", "snssdk1233", "snssdk1128", "instagram", "vnd.youtube",
            "fb", "fb-messenger", "twitter", "whatsapp", "tg", "reddit",
            "spotify", "discord", "twitch", "market",
        )
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val dlPool = Executors.newSingleThreadExecutor()
    private val sessions = linkedMapOf<String, LiveSession>()
    private var activeKey: String? = null
    private var hostedAppId: String? = null
    private var immersive = false
    private var coherenceActive = false
    private var frameLeft = 0
    private var frameTop = 0
    private var frameWidth = 0
    private var frameHeight = 0
    private var androidSysTop = 0
    private var androidNavBottom = 0
    private var browserTabSeq = 1

    private val topBar: LinearLayout
    private val appStrip: LinearLayout
    private val appStripTitle: TextView
    private val appSwitcherBtn: TextView
    private val appMenuBtn: TextView
    private val browserStrip: LinearLayout
    private val urlBar: EditText
    private val reloadGlyph: TextView
    private val bookmarkGlyph: TextView
    private val edgeSwitcherBtn: TextView
    private val edgeMenuBtn: TextView
    private val progressBar: ProgressBar
    private val webHost: FrameLayout
    private val bottomEdgeHost: LinearLayout
    private val bottomBar: LinearLayout
    private val switcherBtn: TextView
    private val fullscreenHost: FrameLayout
    private var customView: View? = null
    private var customViewCallback: WebChromeClient.CustomViewCallback? = null

    val isShowing: Boolean get() = visibility == View.VISIBLE

    init {
        setBackgroundColor(Color.BLACK)
        visibility = View.GONE
        isClickable = true

        val mainCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.BLACK)
        }

        // Top bar hosts either Browser omnibox or slim WebApp accent strip.
        topBar = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
        }

        appStrip = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            val px = dp(8)
            setPadding(px, dp(6), px, dp(6))
        }
        appStripTitle = TextView(activity).apply {
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            maxLines = 1
        }
        appStrip.addView(appStripTitle, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f).apply {
            marginStart = dp(4)
        })
        appStrip.addView(barGlyph("↻", Color.WHITE) { activeSession()?.webView?.reload() })
        appSwitcherBtn = barGlyph("⧉ 1", Color.WHITE) { showSwitcherDialog() }.apply {
            textSize = 13f
            visibility = View.GONE
        }
        appStrip.addView(appSwitcherBtn)
        appMenuBtn = barGlyph("⋯", Color.WHITE) { showMenuDialog() }.apply {
            visibility = View.GONE
        }
        appStrip.addView(appMenuBtn)
        appStrip.addView(barGlyph("↗", Color.WHITE) { openInNativeAndroid() })
        appStrip.addView(barGlyph("⛶", Color.WHITE) { toggleImmersive() })
        topBar.addView(appStrip, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        browserStrip = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            val px = dp(6)
            setPadding(px, dp(6), px, dp(6))
        }
        urlBar = EditText(activity).apply {
            hint = "Search or enter URL"
            setHintTextColor(0xFF999999.toInt())
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setSingleLine(true)
            imeOptions = EditorInfo.IME_ACTION_GO
            background = ColorDrawable(0xFF2B2B2B.toInt())
            val p = dp(8)
            setPadding(p, dp(6), p, dp(6))
            setOnEditorActionListener { _, actionId, ev ->
                if (actionId == EditorInfo.IME_ACTION_GO || (ev != null && ev.keyCode == KeyEvent.KEYCODE_ENTER)) {
                    navigateActive(text.toString())
                    true
                } else false
            }
        }
        browserStrip.addView(urlBar, LinearLayout.LayoutParams(0, dp(38), 1f).apply {
            marginEnd = dp(4)
        })
        reloadGlyph = barGlyph("↻", Color.WHITE) { activeSession()?.webView?.reload() }
        bookmarkGlyph = barGlyph("★", Color.WHITE) { toggleBookmarkActive() }
        edgeSwitcherBtn = barGlyph("⧉ 1", Color.WHITE) { showSwitcherDialog() }.apply {
            textSize = 13f
            visibility = View.GONE
        }
        edgeMenuBtn = barGlyph("⋯", Color.WHITE) { showMenuDialog() }.apply {
            visibility = View.GONE
        }
        browserStrip.addView(reloadGlyph)
        browserStrip.addView(bookmarkGlyph)
        browserStrip.addView(edgeSwitcherBtn)
        browserStrip.addView(edgeMenuBtn)
        topBar.addView(browserStrip, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        progressBar = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            visibility = View.GONE
        }
        topBar.addView(progressBar, LinearLayout.LayoutParams(MATCH_PARENT, dp(3)))
        mainCol.addView(topBar, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        webHost = FrameLayout(activity).apply {
            setBackgroundColor(Color.BLACK)
        }
        mainCol.addView(webHost, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))

        // In Coherence Mode, W10M Edge-style bottom omnibox docks right above real W10M ← ⊞ 🔍 nav bar.
        bottomEdgeHost = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
        }
        mainCol.addView(bottomEdgeHost, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        // Authentic W10M bottom navigation bar (shown when Coherence Mode is off)
        bottomBar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(0xFF0A0A0A.toInt())
        }
        bottomBar.addView(navBtn("←") { handleBack() }, LinearLayout.LayoutParams(0, dp(46), 1f))
        bottomBar.addView(navBtn("⊞") { minimizeToWindows() }, LinearLayout.LayoutParams(0, dp(46), 1f))
        switcherBtn = navBtn("⧉ 1") { showSwitcherDialog() }
        bottomBar.addView(switcherBtn, LinearLayout.LayoutParams(0, dp(46), 1f))
        bottomBar.addView(navBtn("⋯") { showMenuDialog() }, LinearLayout.LayoutParams(0, dp(46), 1f))
        mainCol.addView(bottomBar, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        addView(mainCol, LayoutParams(MATCH_PARENT, MATCH_PARENT))

        fullscreenHost = FrameLayout(activity).apply {
            setBackgroundColor(Color.BLACK)
            visibility = View.GONE
        }
        addView(fullscreenHost, LayoutParams(MATCH_PARENT, MATCH_PARENT))

        setOnApplyWindowInsetsListener { _, insets ->
            androidSysTop = insets.getInsets(WindowInsets.Type.statusBars() or WindowInsets.Type.displayCutout()).top
            androidNavBottom = insets.getInsets(WindowInsets.Type.navigationBars() or WindowInsets.Type.ime()).bottom
            syncChromePlacement()
            insets
        }
    }

    fun setCoherenceFrame(active: Boolean, left: Int, top: Int, width: Int, height: Int) {
        val changed = coherenceActive != active ||
            frameLeft != left || frameTop != top || frameWidth != width || frameHeight != height
        coherenceActive = active
        frameLeft = left
        frameTop = top
        frameWidth = width
        frameHeight = height
        if (changed) {
            syncChromePlacement()
            applyChromeTheme()
        }
    }

    fun refreshTheme() {
        applyChromeTheme()
        syncChromePlacement()
    }

    fun onHostHide(appId: String) {
        if (!isShowing) return
        if (hostedAppId == null || hostedAppId.equals(appId, ignoreCase = true)) {
            minimizeToWindows()
        }
    }

    fun onHostBack(appId: String, onExitToStart: () -> Unit) {
        if (!isShowing) {
            onExitToStart()
            return
        }
        if (customView != null) {
            exitFullscreen()
            return
        }
        if (immersive) {
            immersive = false
            syncChromePlacement()
            applyChromeTheme()
            return
        }
        val active = activeSession()
        if (active != null && active.webView.canGoBack()) {
            active.webView.goBack()
            return
        }
        minimizeToWindows()
        onExitToStart()
    }

    fun openWebApp(appId: String, overrideUrl: String = "", fromWindowsGuest: Boolean = false) {
        hostedAppId = if (fromWindowsGuest) appId.ifBlank { null } else null
        val spec = WebAppCatalog.find(activity, appId) ?: WebAppSpec(
            id = if (appId.isBlank()) "chromium" else appId,
            title = if (overrideUrl.isNotBlank()) Uri.parse(overrideUrl).host ?: "Chromium" else "Chromium",
            url = overrideUrl.ifBlank { BrowserStore.searchEngine(activity).homeUrl },
            accentColor = Colors.of(activity).accent or (0xFF shl 24),
            category = "Web",
            glyph = "C",
            isBrowser = overrideUrl.isBlank() || appId.equals("chromium", true),
        )
        val urlToLoad = overrideUrl.takeIf { it.startsWith("http://") || it.startsWith("https://") }
        val key = if (spec.isBrowser) {
            if (urlToLoad != null) "browser_${browserTabSeq++}"
            else sessions.keys.firstOrNull { it.startsWith("browser_") } ?: "browser_${browserTabSeq++}"
        } else {
            "app_${spec.id}"
        }

        val existing = sessions[key]
        if (existing != null) {
            existing.lastUsedMs = System.currentTimeMillis()
            if (urlToLoad != null && urlToLoad != existing.currentUrl) {
                existing.currentUrl = urlToLoad
                existing.webView.loadUrl(urlToLoad)
            }
            activateSession(key)
        } else {
            val targetUrl = urlToLoad ?: spec.url.ifBlank { BrowserStore.searchEngine(activity).homeUrl }
            createAndActivateSession(key, spec, targetUrl, incognito = false)
        }
        showOverlay()
    }

    fun openNewBrowserTab(url: String? = null, incognito: Boolean = false) {
        val home = url?.takeIf { it.isNotBlank() } ?: BrowserStore.searchEngine(activity).homeUrl
        val spec = WebAppSpec(
            id = "chromium",
            title = if (incognito) "InPrivate" else "Chromium",
            url = home,
            accentColor = if (incognito) 0xFF374151.toInt() else (Colors.of(activity).accent or (0xFF shl 24)),
            category = "Browser",
            glyph = "C",
            isBrowser = true,
        )
        val key = "browser_${browserTabSeq++}"
        createAndActivateSession(key, spec, home, incognito)
        showOverlay()
    }

    fun handleBack(): Boolean {
        if (customView != null) {
            exitFullscreen()
            return true
        }
        if (immersive) {
            immersive = false
            syncChromePlacement()
            applyChromeTheme()
            return true
        }
        val active = activeSession()
        if (active != null && active.webView.canGoBack()) {
            active.webView.goBack()
            return true
        }
        minimizeToWindows()
        return true
    }

    fun minimizeToWindows() {
        exitFullscreen()
        hostedAppId = null
        visibility = View.GONE
        if (!BrowserStore.backgroundAudio(activity)) {
            activeSession()?.webView?.onPause()
        }
        onMinimizedToWindows()
    }

    fun release() {
        for (s in sessions.values) {
            runCatching {
                webHost.removeView(s.webView)
                s.webView.destroy()
            }
        }
        sessions.clear()
        dlPool.shutdownNow()
    }

    private fun showOverlay() {
        visibility = View.VISIBLE
        bringToFront()
        syncChromePlacement()
        applyChromeTheme()
        updateSwitcherCount()
        requestApplyInsets()
    }

    private fun activeSession(): LiveSession? = activeKey?.let { sessions[it] }

    private fun evictIfNeeded() {
        while (sessions.size >= MAX_SESSIONS) {
            val oldest = sessions.values.minByOrNull { it.lastUsedMs } ?: break
            closeSession(oldest.key, autoFallback = false)
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun createAndActivateSession(key: String, spec: WebAppSpec, url: String, incognito: Boolean) {
        evictIfNeeded()
        val wv = WebView(activity)
        configureWebView(wv, spec, incognito)
        val session = LiveSession(
            key = key,
            spec = spec,
            incognito = incognito,
            webView = wv,
            title = spec.title,
            currentUrl = url,
            desktopMode = spec.desktopUa,
            lastUsedMs = System.currentTimeMillis(),
        )
        sessions[key] = session
        webHost.addView(wv, LayoutParams(MATCH_PARENT, MATCH_PARENT))
        activateSession(key)
        wv.loadUrl(url)
    }

    private fun activateSession(key: String) {
        val target = sessions[key] ?: return
        activeKey = key
        target.lastUsedMs = System.currentTimeMillis()
        for (s in sessions.values) {
            s.webView.visibility = if (s.key == key) View.VISIBLE else View.GONE
        }
        target.webView.onResume()
        syncChromePlacement()
        applyChromeTheme()
        updateSwitcherCount()
        if (target.spec.isBrowser) {
            urlBar.setText(target.currentUrl)
        } else {
            appStripTitle.text = target.spec.title
        }
    }

    private fun closeSession(key: String, autoFallback: Boolean = true) {
        val removed = sessions.remove(key) ?: return
        runCatching {
            webHost.removeView(removed.webView)
            removed.webView.stopLoading()
            removed.webView.destroy()
        }
        if (activeKey == key) {
            activeKey = null
            if (autoFallback) {
                val next = sessions.values.maxByOrNull { it.lastUsedMs }
                if (next != null) activateSession(next.key)
                else minimizeToWindows()
            }
        }
        updateSwitcherCount()
    }

    private fun moveStripTo(child: View, parent: LinearLayout, heightPx: Int) {
        if (child.parent === parent) return
        (child.parent as? android.view.ViewGroup)?.removeView(child)
        parent.addView(child, LinearLayout.LayoutParams(MATCH_PARENT, heightPx))
    }

    private fun isFramed(): Boolean =
        coherenceActive && !immersive && customView == null && frameWidth > 0 && frameHeight > 0

    private fun syncChromePlacement() {
        val framed = isFramed()
        val isBrowser = activeSession()?.spec?.isBrowser ?: true
        val lp = (layoutParams as? FrameLayout.LayoutParams)
            ?: FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT)
        if (framed) {
            lp.width = frameWidth
            lp.height = frameHeight
            lp.leftMargin = frameLeft
            lp.topMargin = frameTop
            lp.gravity = Gravity.TOP or Gravity.START
            topBar.setPadding(0, 0, 0, 0)
            bottomBar.setPadding(0, 0, 0, 0)
            bottomBar.visibility = View.GONE
            edgeSwitcherBtn.visibility = View.VISIBLE
            edgeMenuBtn.visibility = View.VISIBLE
            appSwitcherBtn.visibility = View.VISIBLE
            appMenuBtn.visibility = View.VISIBLE
            if (isBrowser) {
                moveStripTo(progressBar, bottomEdgeHost, dp(3))
                moveStripTo(browserStrip, bottomEdgeHost, WRAP_CONTENT)
                topBar.visibility = View.GONE
                bottomEdgeHost.visibility = View.VISIBLE
            } else {
                moveStripTo(browserStrip, topBar, WRAP_CONTENT)
                moveStripTo(progressBar, topBar, dp(3))
                bottomEdgeHost.visibility = View.GONE
                topBar.visibility = View.VISIBLE
            }
        } else {
            lp.width = MATCH_PARENT
            lp.height = MATCH_PARENT
            lp.leftMargin = 0
            lp.topMargin = 0
            lp.gravity = Gravity.TOP or Gravity.START
            topBar.setPadding(0, if (immersive) 0 else androidSysTop, 0, 0)
            bottomBar.setPadding(0, 0, 0, if (immersive) 0 else androidNavBottom)
            moveStripTo(browserStrip, topBar, WRAP_CONTENT)
            moveStripTo(progressBar, topBar, dp(3))
            bottomEdgeHost.visibility = View.GONE
            bottomBar.visibility = if (immersive) View.GONE else View.VISIBLE
            edgeSwitcherBtn.visibility = View.GONE
            edgeMenuBtn.visibility = View.GONE
            appSwitcherBtn.visibility = View.GONE
            appMenuBtn.visibility = View.GONE
            topBar.visibility = if (immersive) View.GONE else View.VISIBLE
        }
        layoutParams = lp
        requestLayout()
    }

    private fun applyChromeTheme() {
        val colors = Colors.of(activity)
        val active = activeSession()
        val isBrowser = active?.spec?.isBrowser ?: true
        val accent = active?.spec?.accentColor ?: colors.accent
        val isIncognito = active?.incognito == true
        val lightChrome = !isIncognito && colors.light && isFramed()
        val stripBg = when {
            isIncognito -> 0xFF1F2937.toInt()
            lightChrome -> 0xFFF2F2F2.toInt()
            else -> 0xFF141414.toInt()
        }
        val stripFg = if (lightChrome) Color.BLACK else Color.WHITE
        val inputBg = when {
            isIncognito -> 0xFF374151.toInt()
            lightChrome -> 0xFFE0E0E0.toInt()
            else -> 0xFF2B2B2B.toInt()
        }
        progressBar.progressDrawable.setTint(colors.accent or (0xFF shl 24))
        topBar.setBackgroundColor(if (isBrowser) stripBg else (accent or (0xFF shl 24)))
        bottomEdgeHost.setBackgroundColor(stripBg)
        appStrip.setBackgroundColor(accent or (0xFF shl 24))
        browserStrip.setBackgroundColor(stripBg)
        urlBar.setBackgroundColor(inputBg)
        urlBar.setTextColor(stripFg)
        urlBar.setHintTextColor(if (lightChrome) 0xFF666666.toInt() else 0xFF999999.toInt())
        reloadGlyph.setTextColor(stripFg)
        bookmarkGlyph.setTextColor(stripFg)
        edgeSwitcherBtn.setTextColor(stripFg)
        edgeMenuBtn.setTextColor(stripFg)
        appStrip.visibility = if (isBrowser) View.GONE else View.VISIBLE
        browserStrip.visibility = if (isBrowser) View.VISIBLE else View.GONE
        if (!isFramed()) {
            topBar.visibility = if (immersive) View.GONE else View.VISIBLE
            bottomBar.visibility = if (immersive) View.GONE else View.VISIBLE
        }
    }

    private fun updateSwitcherCount() {
        val label = "⧉ ${sessions.size.coerceAtLeast(1)}"
        switcherBtn.text = label
        edgeSwitcherBtn.text = label
        appSwitcherBtn.text = label
    }

    private fun toggleImmersive() {
        immersive = !immersive
        syncChromePlacement()
        applyChromeTheme()
        if (immersive) {
            Toast.makeText(activity, "Press Back to show navigation bars", Toast.LENGTH_SHORT).show()
        }
    }

    private fun navigateActive(raw: String) {
        val url = BrowserStore.resolveInput(activity, raw)
        val active = activeSession() ?: return openNewBrowserTab(url)
        active.currentUrl = url
        active.webView.loadUrl(url)
    }

    private fun toggleBookmarkActive() {
        val active = activeSession() ?: return
        val added = BrowserStore.toggleBookmark(activity, active.title, active.currentUrl)
        Toast.makeText(activity, if (added) "Bookmarked" else "Bookmark removed", Toast.LENGTH_SHORT).show()
    }

    private fun openInNativeAndroid() {
        val active = activeSession() ?: return
        val url = active.currentUrl.ifBlank { active.spec.url }
        val pkg = active.spec.androidPackage
        val opened = if (!pkg.isNullOrBlank()) {
            runCatching {
                val i = Intent(Intent.ACTION_VIEW, Uri.parse(url)).setPackage(pkg)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                activity.startActivity(i)
                true
            }.getOrDefault(false) || runCatching {
                val launch = activity.packageManager.getLaunchIntentForPackage(pkg) ?: return@runCatching false
                activity.startActivity(launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                true
            }.getOrDefault(false)
        } else {
            runCatching {
                activity.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                true
            }.getOrDefault(false)
        }
        if (!opened) {
            Toast.makeText(activity, "Native Android app not installed", Toast.LENGTH_SHORT).show()
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun configureWebView(wv: WebView, spec: WebAppSpec, incognito: Boolean) {
        val s = wv.settings
        s.javaScriptEnabled = true
        s.domStorageEnabled = !incognito
        s.databaseEnabled = !incognito
        s.mediaPlaybackRequiresUserGesture = false
        s.allowFileAccess = true
        s.useWideViewPort = true
        s.loadWithOverviewMode = true
        s.setSupportZoom(true)
        s.builtInZoomControls = true
        s.displayZoomControls = false
        s.setSupportMultipleWindows(true)
        s.javaScriptCanOpenWindowsAutomatically = true
        s.mixedContentMode = WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE
        s.loadsImagesAutomatically = !BrowserStore.dataSaver(activity)
        s.userAgentString = if (spec.desktopUa) WebAppCatalog.desktopUserAgent(activity) else WebAppCatalog.mobileUserAgent(activity)
        s.cacheMode = if (incognito) WebSettings.LOAD_NO_CACHE else WebSettings.LOAD_DEFAULT
        if (Build.VERSION.SDK_INT >= 33) {
            s.isAlgorithmicDarkeningAllowed = BrowserStore.forceDarkMode(activity)
        }

        CookieManager.getInstance().setAcceptCookie(!incognito)
        CookieManager.getInstance().setAcceptThirdPartyCookies(wv, !incognito)

        wv.setLayerType(View.LAYER_TYPE_HARDWARE, null)

        wv.webViewClient = object : WebViewClient() {
            override fun shouldInterceptRequest(view: WebView?, request: WebResourceRequest?): WebResourceResponse? {
                if (BrowserStore.adBlockEnabled(this@ChromiumDockOverlay.activity) && AdBlocker.isBlocked(request?.url)) {
                    return AdBlocker.emptyResponse()
                }
                return super.shouldInterceptRequest(view, request)
            }

            override fun shouldOverrideUrlLoading(view: WebView?, request: WebResourceRequest?): Boolean {
                val uri = request?.url ?: return false
                val scheme = uri.scheme?.lowercase(Locale.US) ?: return false
                if (scheme == "http" || scheme == "https" || scheme == "about" || scheme == "data" || scheme == "blob") {
                    return false
                }
                // Neutralize intent:// traps and extract browser fallback URL when provided.
                if (scheme == "intent") {
                    val fallback = extractIntentFallback(uri.toString())
                    if (fallback != null) view?.loadUrl(fallback)
                    return true
                }
                // Swallow mobile web-app redirect schemes so YouTube/TikTok/Instagram stay inside Chromium.
                if (scheme in APP_SCHEME_TRAPS) return true
                return true
            }

            override fun onPageFinished(view: WebView?, url: String?) {
                super.onPageFinished(view, url)
                val session = sessions.values.firstOrNull { it.webView === view } ?: return
                if (!url.isNullOrBlank()) {
                    session.currentUrl = url
                    if (session.key == activeKey && session.spec.isBrowser && !urlBar.hasFocus()) {
                        urlBar.setText(url)
                    }
                    if (!session.incognito) {
                        BrowserStore.recordHistory(this@ChromiumDockOverlay.activity, session.title, url)
                    }
                }
            }
        }

        wv.webChromeClient = object : WebChromeClient() {
            override fun onProgressChanged(view: WebView?, newProgress: Int) {
                if (view === activeSession()?.webView) {
                    this@ChromiumDockOverlay.progressBar.visibility =
                        if (newProgress in 1..99) View.VISIBLE else View.GONE
                    this@ChromiumDockOverlay.progressBar.progress = newProgress
                }
            }

            override fun onReceivedTitle(view: WebView?, title: String?) {
                val session = sessions.values.firstOrNull { it.webView === view } ?: return
                if (!title.isNullOrBlank()) {
                    session.title = title
                }
            }

            override fun onShowCustomView(view: View?, callback: CustomViewCallback?) {
                if (view == null) return
                if (customView != null) {
                    callback?.onCustomViewHidden()
                    return
                }
                customView = view
                customViewCallback = callback
                fullscreenHost.removeAllViews()
                fullscreenHost.addView(view, LayoutParams(MATCH_PARENT, MATCH_PARENT))
                fullscreenHost.visibility = View.VISIBLE
                syncChromePlacement()
                activity.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            }

            override fun onHideCustomView() {
                exitFullscreen()
            }

            override fun onShowFileChooser(
                webView: WebView?,
                filePathCallback: ValueCallback<Array<Uri>>?,
                fileChooserParams: FileChooserParams?,
            ): Boolean {
                if (filePathCallback == null) return false
                onRequestFileChooser(filePathCallback)
                return true
            }

            override fun onPermissionRequest(request: PermissionRequest?) {
                if (request == null) return
                onRequestMediaPermissions(request)
            }

            override fun onGeolocationPermissionsShowPrompt(origin: String?, callback: GeolocationPermissions.Callback?) {
                if (origin == null || callback == null) return
                onRequestGeolocation(origin, callback)
            }

            override fun onCreateWindow(
                view: WebView?,
                isDialog: Boolean,
                isUserGesture: Boolean,
                resultMsg: android.os.Message?,
            ): Boolean {
                val hit = view?.hitTestResult ?: return false
                val data = hit.extra
                if (!data.isNullOrBlank() && (data.startsWith("http://") || data.startsWith("https://"))) {
                    openNewBrowserTab(data)
                }
                return false
            }
        }

        wv.setDownloadListener { url, userAgent, contentDisposition, mimeType, _ ->
            startDownloadToWindows(url, userAgent, contentDisposition, mimeType)
        }
    }

    private fun exitFullscreen() {
        val v = customView ?: return
        fullscreenHost.removeView(v)
        fullscreenHost.visibility = View.GONE
        customView = null
        customViewCallback?.onCustomViewHidden()
        customViewCallback = null
        syncChromePlacement()
        activity.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
    }

    private fun extractIntentFallback(intentUrl: String): String? {
        val key = "S.browser_fallback_url="
        val idx = intentUrl.indexOf(key)
        if (idx < 0) return null
        val start = idx + key.length
        val end = intentUrl.indexOf(';', start).let { if (it < 0) intentUrl.length else it }
        val decoded = runCatching { Uri.decode(intentUrl.substring(start, end)) }.getOrNull() ?: return null
        return decoded.takeIf { it.startsWith("http://") || it.startsWith("https://") }
    }

    private fun startDownloadToWindows(url: String, userAgent: String, contentDisposition: String, mimeType: String) {
        val fileName = URLUtil.guessFileName(url, contentDisposition, mimeType).ifBlank { "download.bin" }
        val dlDir = File(Windows(activity).drive, "Data/Users/Public/Downloads").apply { mkdirs() }
        val target = File(dlDir, fileName)
        Toast.makeText(activity, "Downloading $fileName…", Toast.LENGTH_SHORT).show()
        dlPool.execute {
            runCatching {
                val conn = URL(url).openConnection() as HttpURLConnection
                conn.connectTimeout = 15_000
                conn.readTimeout = 30_000
                conn.setRequestProperty("User-Agent", userAgent)
                CookieManager.getInstance().getCookie(url)?.let { conn.setRequestProperty("Cookie", it) }
                conn.inputStream.use { input ->
                    target.outputStream().use { output ->
                        input.copyTo(output, 64 * 1024)
                    }
                }
                BrowserStore.recordDownload(activity, fileName, target.absolutePath)
                mainHandler.post {
                    val ext = target.extension.lowercase(Locale.US)
                    if (ext in setOf("appx", "appxbundle", "msix", "msixbundle", "xap", "cer")) {
                        AlertDialog.Builder(activity)
                            .setTitle("Downloaded $fileName")
                            .setMessage("Install this Windows 10 Mobile package now?")
                            .setPositiveButton("Install") { _, _ ->
                                activity.startActivity(
                                    Intent(activity, InstallActivity::class.java)
                                        .setAction(Intent.ACTION_VIEW)
                                        .setData(Uri.fromFile(target)),
                                )
                            }
                            .setNegativeButton("Later", null)
                            .show()
                    } else {
                        Toast.makeText(activity, "Saved to C:\\Data\\Users\\Public\\Downloads\\$fileName", Toast.LENGTH_LONG).show()
                    }
                }
            }.onFailure {
                mainHandler.post {
                    Toast.makeText(activity, "Download failed: ${it.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun showSwitcherDialog() {
        val entries = mutableListOf<Pair<String, () -> Unit>>()
        entries += "⊞  Windows 10 Mobile (Desktop/Start)" to { minimizeToWindows() }
        for (s in sessions.values.sortedByDescending { it.lastUsedMs }) {
            val mark = if (s.key == activeKey) "● " else ""
            val tag = if (s.incognito) " [InPrivate]" else ""
            entries += "$mark${s.spec.title}: ${s.title.take(28)}$tag" to { activateSession(s.key) }
        }
        entries += "+  New Chromium Tab" to { openNewBrowserTab() }
        entries += "✕  Close Active Session" to { activeKey?.let { closeSession(it) } }
        val labels = entries.map { it.first }.toTypedArray()
        AlertDialog.Builder(activity)
            .setTitle("WinDroid10M Switcher (${sessions.size}/$MAX_SESSIONS live)")
            .setItems(labels) { _, which -> entries[which].second() }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun showMenuDialog() {
        val active = activeSession() ?: return
        val adBlock = BrowserStore.adBlockEnabled(activity)
        val dark = BrowserStore.forceDarkMode(activity)
        val dataSaver = BrowserStore.dataSaver(activity)
        val coh = BrowserStore.coherenceMode(activity)
        val items = listOf(
            "Coherence Mode (Inside W10M): ${if (coh) "ON" else "OFF"}" to {
                BrowserStore.setCoherenceMode(activity, !coh)
                onCoherenceChanged()
            },
            "New Chromium Tab" to { openNewBrowserTab() },
            "New InPrivate Tab" to { openNewBrowserTab(incognito = true) },
            "Desktop Site: ${if (active.desktopMode) "ON" else "OFF"}" to {
                active.desktopMode = !active.desktopMode
                active.webView.settings.userAgentString =
                    if (active.desktopMode) WebAppCatalog.desktopUserAgent(activity) else WebAppCatalog.mobileUserAgent(activity)
                active.webView.reload()
            },
            "Ad-Blocker: ${if (adBlock) "ON" else "OFF"}" to {
                BrowserStore.setAdBlockEnabled(activity, !adBlock)
                active.webView.reload()
            },
            "Force Dark Mode: ${if (dark) "ON" else "OFF"}" to {
                BrowserStore.setForceDarkMode(activity, !dark)
                if (Build.VERSION.SDK_INT >= 33) {
                    active.webView.settings.isAlgorithmicDarkeningAllowed = !dark
                }
                active.webView.reload()
            },
            "Data Saver (No Images): ${if (dataSaver) "ON" else "OFF"}" to {
                BrowserStore.setDataSaver(activity, !dataSaver)
                sessions.values.forEach { it.webView.settings.loadsImagesAutomatically = dataSaver }
                active.webView.reload()
            },
            "Bookmarks" to { showEntriesDialog("Bookmarks", BrowserStore.bookmarks(activity)) { openNewBrowserTab(it.url) } },
            "History" to { showEntriesDialog("History", BrowserStore.history(activity)) { openNewBrowserTab(it.url) } },
            "Downloads" to { showEntriesDialog("Downloads", BrowserStore.downloads(activity)) { } },
            "Pin to W10M Start Screen" to {
                val url = active.currentUrl.ifBlank { active.spec.url }
                val spec = if (active.spec.isBrowser) {
                    WebAppSpec(
                        id = "custom-${WebAppCatalog.slugify(Uri.parse(url).host ?: active.title)}",
                        title = active.title.take(18).ifBlank { "WebApp" },
                        url = url,
                        accentColor = Colors.of(activity).accent or (0xFF shl 24),
                        category = "Custom",
                        glyph = active.title.take(1).uppercase().ifBlank { "W" },
                        desktopUa = active.desktopMode,
                    )
                } else active.spec
                val res = WebAppTilePinner.pin(activity, spec)
                Toast.makeText(
                    activity,
                    when (res) {
                        is WebAppTilePinner.PinResult.Queued -> "Pinned ${spec.title} to W10M Start!"
                        is WebAppTilePinner.PinResult.SavedOnly -> res.reason
                    },
                    Toast.LENGTH_LONG,
                ).show()
            },
            "Open in Android App ↗" to { openInNativeAndroid() },
            "JS Console / View Source" to { showJsConsole(active) },
            "App Store+" to { onOpenStore() },
            "Close ${active.spec.title}" to { closeSession(active.key) },
        )
        AlertDialog.Builder(activity)
            .setTitle("${active.spec.title} · Chromium ${WebAppCatalog.chromiumMajor(activity)}")
            .setItems(items.map { it.first }.toTypedArray()) { _, which -> items[which].second() }
            .setNegativeButton("Close", null)
            .show()
    }

    private fun showEntriesDialog(title: String, list: List<WebEntry>, onPick: (WebEntry) -> Unit) {
        if (list.isEmpty()) {
            Toast.makeText(activity, "$title is empty", Toast.LENGTH_SHORT).show()
            return
        }
        val fmt = SimpleDateFormat("MM-dd HH:mm", Locale.US)
        val labels = list.map { "${it.title}\n${it.url} · ${fmt.format(Date(it.timestamp))}" }.toTypedArray()
        AlertDialog.Builder(activity)
            .setTitle(title)
            .setItems(labels) { _, which -> onPick(list[which]) }
            .setNegativeButton("Close", null)
            .show()
    }

    private fun showJsConsole(session: LiveSession) {
        val input = EditText(activity).apply {
            hint = "document.title"
            setSingleLine(false)
        }
        AlertDialog.Builder(activity)
            .setTitle("DevTools JS Console")
            .setView(input)
            .setPositiveButton("Run") { _, _ ->
                val expr = input.text.toString().ifBlank { "document.title" }
                session.webView.evaluateJavascript(expr) { result ->
                    val out = TextView(activity).apply {
                        text = result ?: "null"
                        typeface = Typeface.MONOSPACE
                        val p = dp(14)
                        setPadding(p, p, p, p)
                    }
                    AlertDialog.Builder(activity)
                        .setTitle("Result")
                        .setView(ScrollView(activity).apply { addView(out) })
                        .setPositiveButton("OK", null)
                        .show()
                }
            }
            .setNeutralButton("Page Source") { _, _ ->
                session.webView.evaluateJavascript("document.documentElement.outerHTML.slice(0,8000)") { html ->
                    val out = TextView(activity).apply {
                        text = html ?: ""
                        typeface = Typeface.MONOSPACE
                        textSize = 11f
                        val p = dp(12)
                        setPadding(p, p, p, p)
                    }
                    AlertDialog.Builder(activity)
                        .setTitle("Source (first 8 KB)")
                        .setView(ScrollView(activity).apply { addView(out) })
                        .setPositiveButton("OK", null)
                        .show()
                }
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun barGlyph(glyph: String, color: Int, onClick: () -> Unit): TextView = TextView(activity).apply {
        text = glyph
        setTextColor(color)
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 18f)
        gravity = Gravity.CENTER
        layoutParams = LinearLayout.LayoutParams(dp(38), dp(38))
        setOnClickListener { onClick() }
    }

    private fun navBtn(glyph: String, onClick: () -> Unit): TextView = TextView(activity).apply {
        text = glyph
        setTextColor(Color.WHITE)
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 17f)
        gravity = Gravity.CENTER
        setOnClickListener { onClick() }
    }

    private fun dp(n: Int): Int = (n * resources.displayMetrics.density).toInt()
}
