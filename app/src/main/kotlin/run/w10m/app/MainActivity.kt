package run.w10m.app

import android.Manifest
import android.app.Activity
import android.app.ActivityManager
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import android.view.Gravity
import android.view.KeyEvent
import android.view.Surface
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowManager
import android.webkit.GeolocationPermissions
import android.webkit.PermissionRequest
import android.webkit.ValueCallback
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.TextView
import android.widget.Toast
import android.window.OnBackInvokedDispatcher
import tech.rtmhd.windroid10m.store.StoreHubActivity
import tech.rtmhd.windroid10m.tools.ClipboardSync
import tech.rtmhd.windroid10m.ui.QuickDockSheet
import tech.rtmhd.windroid10m.web.ChromiumDockOverlay

/** The screen of Windows; before it is there, how far it is; and the button for the settings over both. */
class MainActivity : Activity() {
    private lateinit var session: Session
    private lateinit var updater: AppUpdater
    private lateinit var screen: Screen
    private lateinit var viewport: FrameLayout
    private lateinit var root: FrameLayout
    private lateinit var chromeLayer: FrameLayout
    private lateinit var chromiumDock: ChromiumDockOverlay
    private lateinit var quickDock: QuickDockSheet
    private lateinit var panel: Panel

    /** Cover any remaining frame from a previous session until Windows paints its first one. */
    private lateinit var black: View
    private lateinit var guide: Guide

    /** The settings' button at the top, where Windows is not there, and that beside Windows' keys. */
    private lateinit var menu: ImageView
    private lateinit var gear: Gear
    private lateinit var dockBtn: TextView
    private lateinit var fpsBadge: TextView
    private lateinit var look: Look
    @Volatile private var hudFrames = 0
    @Volatile private var hudSinceNs = 0L

    private var webFileCallback: ValueCallback<Array<Uri>>? = null
    private var pendingMediaPermission: PermissionRequest? = null
    private var pendingGeoOrigin: String? = null
    private var pendingGeoCallback: GeolocationPermissions.Callback? = null
    private var w10mTopFrac = 0.038f
    private var w10mBottomFrac = 0.075f

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState == null) byIcon(intent)
        // Android has a task of its own for the home screen, and would make a second page beside the one in it.
        if (Home.held(this) && !intent.hasCategory(Intent.CATEGORY_HOME)) {
            startActivity(Home.windows(this))
            atOnce()
            return finish()
        }
        session = Session.get(this)
        // The other way round: Windows was opened before it became the home screen, or is it no more.
        (session.page as? MainActivity)?.takeIf { !it.isFinishing && !it.isDestroyed }?.finish()
        updater = AppUpdater.get(this)
        updater.onAppStart()

        screen = Screen(this)
        chromeLayer = FrameLayout(this)
        chromiumDock = ChromiumDockOverlay(
            activity = this,
            onRequestFileChooser = { cb ->
                webFileCallback?.onReceiveValue(null)
                webFileCallback = cb
                try {
                    val i = Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE)
                        .setType("*/*")
                        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                    startActivityForResult(i, WEB_FILE_CHOOSER)
                } catch (_: Exception) {
                    webFileCallback?.onReceiveValue(null)
                    webFileCallback = null
                }
            },
            onRequestMediaPermissions = { req ->
                val perms = mutableListOf<String>()
                for (r in req.resources) {
                    if (r == PermissionRequest.RESOURCE_VIDEO_CAPTURE && checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
                        perms += Manifest.permission.CAMERA
                    }
                    if (r == PermissionRequest.RESOURCE_AUDIO_CAPTURE && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                        perms += Manifest.permission.RECORD_AUDIO
                    }
                }
                if (perms.isEmpty()) req.grant(req.resources)
                else {
                    pendingMediaPermission = req
                    requestPermissions(perms.toTypedArray(), WEB_MEDIA)
                }
            },
            onRequestGeolocation = { origin, cb ->
                if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED) {
                    cb.invoke(origin, true, false)
                } else {
                    pendingGeoOrigin = origin
                    pendingGeoCallback = cb
                    requestPermissions(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION), WEB_GEO)
                }
            },
            onOpenStore = {
                startActivity(Intent(this@MainActivity, StoreHubActivity::class.java))
            },
            onMinimizedToWindows = {
                Bars.hide(window, session.state == Session.State.Running)
                placeMenu()
            },
            onCoherenceChanged = {
                updateCoherenceBounds()
                placeMenu()
            },
        )
        quickDock = QuickDockSheet(
            context = this,
            onLaunchApp = { spec ->
                updateCoherenceBounds()
                chromiumDock.openWebApp(spec.id, spec.url)
            },
            onOpenStore = { startActivity(Intent(this@MainActivity, StoreHubActivity::class.java)) },
            onSyncClipboard = {
                val ok = ClipboardSync.pushAndroidToWindows(this@MainActivity, session, force = true)
                Toast.makeText(
                    this@MainActivity,
                    if (ok) "Clipboard pushed to Windows 10 Mobile" else "Nothing to sync (or Windows not running)",
                    Toast.LENGTH_SHORT,
                ).show()
            },
            onTogglePortal = {
                val portal = WebPortal.get(this@MainActivity)
                if (portal.running) {
                    portal.stop()
                    Toast.makeText(this@MainActivity, "Web Portal stopped", Toast.LENGTH_SHORT).show()
                } else if (portal.start()) {
                    Toast.makeText(this@MainActivity, "Portal: ${portal.primaryUrl()}", Toast.LENGTH_LONG).show()
                } else {
                    Toast.makeText(this@MainActivity, R.string.portal_start_failed, Toast.LENGTH_SHORT).show()
                }
            },
            onOpenInstaller = { startActivity(Intent(this@MainActivity, InstallActivity::class.java)) },
            onOpenSettings = { settings(null) },
            onBackToWindows = {
                if (chromiumDock.isShowing) chromiumDock.minimizeToWindows()
            },
        )
        viewport = FrameLayout(this).apply {
            addView(screen, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.CENTER))
        }
        root = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
            addView(viewport, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            addView(chromeLayer, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            addView(chromiumDock, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            addView(quickDock, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            setOnApplyWindowInsetsListener { v, insets ->
                bars = Bars.top(v, insets)
                placeMenu()
                insets
            }
        }
        // Not at once: Android forgets a view that gets another size while the others are being placed.
        screen.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            root.post {
                placeMenu()
                updateCoherenceBounds()
            }
        }
        setContentView(root)
        pages()

        session.page = this
        screen.onSeen = { yes ->
            surfaceReady = yes
            applyDisplayRefreshRate()
            // The page before this one can lose its surface after this one has got its own; Windows would stop drawing.
            if (session.page === this) session.seen(yes)
            updateSensors()
        }
        screen.onTouch = { ms, fingers ->
            if (session.state == Session.State.Running) session.link?.touch(ms, fingers)
        }
        screen.onPull = { from -> if (from * look.shape.width <= Keys.HIGH * look.shape.unit) session.keys.swiped() }
        session.onKeys = ::placeMenu
        session.onNewFrame = { f, part ->
            screen.show(f, part)
            if (session.windows.showFps) countHudFrame()
        }
        session.frame?.let { screen.show(it) }
        session.onState = {
            show(it)
            updateSensors()
        }
        session.onNewColors = { show(session.state) }
        session.onOpenWebApp = { appId, url ->
            runOnUiThread {
                updateCoherenceBounds()
                chromiumDock.openWebApp(appId, url, fromWindowsGuest = true)
            }
        }
        session.onHideWebApp = { appId ->
            runOnUiThread { chromiumDock.onHostHide(appId) }
        }
        session.onWebAppBack = { appId ->
            runOnUiThread {
                chromiumDock.onHostBack(appId) {
                    session.link?.let { l ->
                        l.key(0x5B, true)  // VK_LWIN: return cleanly to W10M Start Screen
                        l.key(0x5B, false)
                    }
                }
            }
        }
        session.onWebAppBounds = { topPm, botPm ->
            runOnUiThread {
                w10mTopFrac = (topPm / 1000f).coerceIn(0f, 0.35f)
                w10mBottomFrac = (botPm / 1000f).coerceIn(0f, 0.35f)
                updateCoherenceBounds()
            }
        }
        session.onOpenStore = { query ->
            runOnUiThread {
                startActivity(Intent(this@MainActivity, StoreHubActivity::class.java).putExtra(StoreHubActivity.EXTRA_QUERY, query))
            }
        }
        volumeControlStream = android.media.AudioManager.STREAM_MUSIC
        session.onSoundHint = { h ->
            val text = when (h) {
                Sound.Hint.ANOTHER_APP_PLAYS -> R.string.sound_another_app_plays
                Sound.Hint.NO_STREAM -> R.string.sound_no_stream
            }
            runOnUiThread { Toast.makeText(this, text, Toast.LENGTH_LONG).show() }
        }
        root.viewTreeObserver.addOnWindowFocusChangeListener { has ->
            updateSensors()
            if (has && !openedInside()) pinAgain()
        }
        session.camera.onAsk = ::askForCamera
        session.microphone.onAsk = ::askForMicrophone
        session.wifi.onAsk = ::askForNames
        session.wifi.onPanel = ::openNetworks
        session.openAndroidApp = ::openAndroidApp
        applyDisplayRefreshRate()
        updateFpsHud()
        show(session.state)
        // The language may have changed, which makes this page anew: then the apps have other names.
        if (session.state == Session.State.Running) session.androidApps.soon(3000)
        handleLaunchExtras(intent)

        // For apps that target 36 Android 16 calls nothing else.
        if (Build.VERSION.SDK_INT >= 33) onBackInvokedDispatcher.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, ::back)
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 1)
        }
    }

    private fun handleLaunchExtras(intent: Intent?) {
        if (intent == null) return
        if (intent.getBooleanExtra(EXTRA_OPEN_DOCK, false)) {
            quickDock.show()
            intent.removeExtra(EXTRA_OPEN_DOCK)
            return
        }
        val appId = intent.getStringExtra(EXTRA_OPEN_WEBAPP)
        if (!appId.isNullOrBlank()) {
            val url = intent.getStringExtra(EXTRA_OPEN_URL).orEmpty()
            updateCoherenceBounds()
            chromiumDock.openWebApp(appId, url)
            intent.removeExtra(EXTRA_OPEN_WEBAPP)
            intent.removeExtra(EXTRA_OPEN_URL)
        }
    }

    /** The app's own pages, in Windows' colours. */
    private fun pages() {
        look = Look(this)
        chromeLayer.removeAllViews()
        val seen = ::gear.isInitialized && gear.known
        panel = Panel(this, look, session, ::pick, { startActivity(Intent(this, AppsActivity::class.java)) }) { settings(SettingsActivity.LOGS) }
        black = View(this).apply { setBackgroundColor(Color.BLACK) }
        guide = Guide(this, look, session.windows.limit, start = { session.start() }, despite = { session.startDespite() })
        menu = look.iconButton(R.drawable.ic_settings, R.string.menu) { settings(null) }
        gear = Gear(this, look, screen) { settings(null) }.apply { known = seen }
        dockBtn = TextView(this).apply {
            text = "⊞"
            gravity = Gravity.CENTER
            textSize = 20f
            setTextColor(Color.WHITE)
            setOnClickListener { quickDock.show() }
        }
        fpsBadge = TextView(this).apply {
            typeface = Typeface.MONOSPACE
            textSize = 11f
            setTextColor(0xFF4ADE80.toInt())
            setBackgroundColor(0x88000000.toInt())
            val px = look.epx(8)
            val py = look.epx(4)
            setPadding(px, py, px, py)
            visibility = View.GONE
        }
        for (p in listOf(panel, black)) chromeLayer.addView(p.apply { visibility = View.GONE }, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        chromeLayer.addView(guide, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        chromeLayer.addView(fpsBadge, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP or Gravity.START))
        chromeLayer.addView(dockBtn, FrameLayout.LayoutParams(look.epx(48), look.epx(48), Gravity.TOP or Gravity.END).apply {
            marginEnd = look.epx(50)
        })
        chromeLayer.addView(menu, FrameLayout.LayoutParams(look.epx(48), look.epx(48), Gravity.TOP or Gravity.END))
        chromeLayer.addView(gear, FrameLayout.LayoutParams(0, 0))
        root.requestApplyInsets()
        Bars.under(window)
        updateFpsHud()
    }

    private fun settings(page: String?) {
        startActivity(Intent(this, SettingsActivity::class.java).putExtra(SettingsActivity.FROM_WINDOWS, true).putExtra(SettingsActivity.PAGE, page))
        atOnce()
    }

    /** Positions ChromiumDockOverlay inside real W10M chrome (between status bar and ← ⊞ 🔍 nav bar) when Coherence Mode is on. */
    private fun updateCoherenceBounds() {
        if (!::chromiumDock.isInitialized || !::screen.isInitialized || !::root.isInitialized) return
        val want = tech.rtmhd.windroid10m.web.BrowserStore.coherenceMode(this) &&
            session.state == Session.State.Running &&
            screen.width > 0 && screen.height > 0
        if (want) {
            val topPx = (screen.height * w10mTopFrac).toInt().coerceIn(0, screen.height / 3)
            val botPx = (screen.height * w10mBottomFrac).toInt().coerceIn(0, screen.height / 3)
            val h = (screen.height - topPx - botPx).coerceAtLeast(100)
            chromiumDock.setCoherenceFrame(true, viewport.left + screen.left, viewport.top + screen.top + topPx, screen.width, h)
        } else {
            chromiumDock.setCoherenceFrame(false, 0, 0, root.width, root.height)
        }
    }

    /** Android's bar at the top, or what the camera takes of the screen there. */
    private var bars = 0

    /**
     * Over the app's own pages the settings' button is at the top. With Windows it is one of the keys at the foot, and comes and goes with
     * them. Only as long as Windows has not shown any, though it is on for a while, it is at the top as well: something may be wrong then.
     */
    private fun placeMenu() {
        val windows = session.state == Session.State.Running
        val top = if (session.belowBars) bars else 0
        if (viewport.paddingTop != top) viewport.setPadding(0, top, 0, 0)
        val free = (root.height - top - screen.height) / 2
        val beside = free >= look.epx(40)
        // Below the camera, if that is in the corner's height and there is room.
        val menuY = (if (!windows) bars else top + (if (beside) maxOf((free - look.epx(48)) / 2, minOf(bars - top, free - look.epx(48))) else 0)).toFloat()
        menu.translationY = menuY
        dockBtn.translationY = menuY
        fpsBadge.translationY = menuY
        val fgTint = if (!windows) look.fore else if (beside) 0xBFFFFFFF.toInt() else Color.WHITE
        menu.imageTintList = ColorStateList.valueOf(fgTint)
        dockBtn.setTextColor(fgTint)
        dockBtn.background = ColorDrawable(if (windows && !beside) 0x66000000 else 0)
        dockBtn.alpha = if (windows && !beside) 0.65f else 1f
        root.removeCallbacks(waited)
        val wait = session.keysMissing()
        if (windows && wait > 0) root.postDelayed(waited, wait)
        val nonClosingVisible = session.state != Session.State.Closing && black.visibility != View.VISIBLE
        menu.visibility = if (if (windows) wait == 0L else nonClosingVisible) View.VISIBLE else View.GONE
        dockBtn.visibility = if (nonClosingVisible) View.VISIBLE else View.GONE
        gear.follow(if (windows) session.keys.place else null, never = session.keys.last == null)
    }

    private val waited = Runnable { placeMenu() }

    /** The picture has its surface. Android takes it away when nothing of the page is to be seen any more, not for a question over it. */
    private var surfaceReady = false
    private var resumed = false

    override fun onMultiWindowModeChanged(inMultiWindow: Boolean, config: Configuration) {
        super.onMultiWindowModeChanged(inMultiWindow, config)
        if (::screen.isInitialized) applyDisplayRefreshRate()
    }

    /**
     * Android's own list of networks, in a panel over Windows, or as a page where Android has no such panel. False: it does not open.
     * Not the panel for the internet: that one is a window of the status bar's, and nobody would tell when it is closed.
     */
    private fun openNetworks(): Boolean {
        if (!resumed || session.state != Session.State.Running || settingsBarred()) return false
        return listOf(Settings.Panel.ACTION_WIFI, Settings.ACTION_WIFI_SETTINGS).any { runCatching { startActivity(Intent(it)) }.isSuccess }
    }

    /**
     * An Android app comes over Windows, which stays as it is. Only for a tap that somebody has just made here.
     *
     * While WinDroid is pinned to the screen, Android opens nothing outside of WinDroid's own task. So the app becomes a part of that, if it can be;
     * WinDroid stays pinned. For the others it is unpinned, for which Android locks a phone that has a screen lock.
     */
    private fun openAndroidApp(id: String) {
        if (!resumed || session.state != Session.State.Running) return
        if (id == APP_SETTINGS) return settings(null)
        val pinned = getSystemService(ActivityManager::class.java).lockTaskModeState
        if (pinned == ActivityManager.LOCK_TASK_MODE_NONE) {
            session.androidApps.open(this, id)
            return
        }
        if (!session.androidApps.fitsInside(id)) return openUnpinned(id)
        if (session.androidApps.open(this, id, inside = true)) inside = id to SystemClock.uptimeMillis()
    }

    /** The app that was opened as a part of the pinned task, and when. */
    private var inside: Pair<String, Long>? = null

    /**
     * WinDroid is in front again. If that is at once, the app's first page has only opened another one, in a task of its own, and Android
     * has refused that without a word to anybody. Then the app is opened the other way: true.
     */
    private fun openedInside(): Boolean {
        val (id, at) = inside ?: return false
        inside = null
        if (!resumed || SystemClock.uptimeMillis() - at > AT_ONCE_MS || session.state != Session.State.Running) return false
        if (getSystemService(ActivityManager::class.java).lockTaskModeState != ActivityManager.LOCK_TASK_MODE_PINNED) return false
        openUnpinned(id)
        return true
    }

    private fun openUnpinned(id: String) {
        try {
            if (getSystemService(ActivityManager::class.java).lockTaskModeState != ActivityManager.LOCK_TASK_MODE_PINNED) throw IllegalStateException("managed")
            stopLockTask()
        } catch (_: RuntimeException) {
            return Toast.makeText(this, R.string.pinned_no_apps, Toast.LENGTH_LONG).show()
        }
        pinAgain = true
        if (!session.androidApps.open(this, id)) pinAgain()
    }

    /**
     * WinDroid was pinned to the screen until somebody opened an Android app here: Android opens none in the meantime. When they come back
     * it is pinned again. Android asks each time; after a "no" there it is over.
     */
    private var pinAgain = false

    private fun pinAgain() {
        if (!pinAgain || !resumed || !hasWindowFocus()) return
        pinAgain = false
        if (session.state != Session.State.Running || isInMultiWindowMode) return
        if (getSystemService(ActivityManager::class.java).lockTaskModeState != ActivityManager.LOCK_TASK_MODE_NONE) return
        try {
            startLockTask()
        } catch (e: RuntimeException) { // something else is already coming to the front
            Log.i(Session.TAG, "pinning again", e)
            pinAgain = true
        }
    }

    private fun byIcon(intent: Intent) {
        if (intent.hasCategory(Intent.CATEGORY_LAUNCHER)) Session.get(this).opened()
    }

    /** Android's Home leads here if the user wants it so: then it is Windows' key as well. */
    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        byIcon(intent)
        handleLaunchExtras(intent)
        val link = session.link ?: return
        if (session.state != Session.State.Running || !intent.hasCategory(Intent.CATEGORY_HOME) || intent.getBooleanExtra(Home.AS_IT_IS, false)) return
        link.key(0x5B, true) // VK_LWIN
        link.key(0x5B, false)
    }

    override fun onPause() {
        super.onPause()
        resumed = false
        gear.hide()
        updater.onActivityPaused(this)
        updateSensors()
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        session.wifi.returned()
        applyDisplayRefreshRate()
        updateFpsHud()
        guide.look()
        panel.links()
        askForCamera()
        askForMicrophone()
        askForNames()
        if (session.state == Session.State.Running) {
            ClipboardSync.pushAndroidToWindows(this, session)
        }
        updater.onActivityResumed(this)
        updateSensors()
    }

    /** Readings go to Windows only while this page shows it and has the focus. */
    private fun updateSensors() {
        if (session.page !== this) return
        session.sensors.foreground(resumed && hasWindowFocus() && surfaceReady && session.state == Session.State.Running)
    }

    private fun updateFpsHud() {
        if (!::fpsBadge.isInitialized) return
        val show = session.windows.showFps && session.state == Session.State.Running
        if (show) {
            fpsBadge.visibility = View.VISIBLE
            if (fpsBadge.text.isEmpty()) fpsBadge.text = "${session.targetRefreshRate()} Hz"
        } else {
            fpsBadge.visibility = View.GONE
        }
    }

    private fun countHudFrame() {
        val now = System.nanoTime()
        if (hudSinceNs == 0L) {
            hudSinceNs = now
            hudFrames = 1
            return
        }
        val n = ++hudFrames
        val elapsed = now - hudSinceNs
        if (elapsed >= 1_000_000_000L) {
            val fps = n * 1e9 / elapsed
            hudSinceNs = now
            hudFrames = 0
            val text = "%.1f FPS · %dHz".format(java.util.Locale.ROOT, fps, session.targetRefreshRate())
            runOnUiThread { if (!isDestroyed && ::fpsBadge.isInitialized && session.windows.showFps) fpsBadge.text = text }
        }
    }

    /**
     * Finds the display's highest rate, for Auto and before the kernel starts, and asks for the chosen rate while Windows runs and is seen.
     * A question or Android's own bar over Windows does not end that: Windows goes on behind it, and the rate would change to and fro.
     */
    private fun applyDisplayRefreshRate() {
        val d = Bars.display(this)
        val current = d?.mode
        val modes = if (current == null) emptyList() else d.supportedModes.filter {
            it.physicalWidth == current.physicalWidth && it.physicalHeight == current.physicalHeight
        }.ifEmpty { listOf(current) }
        if (modes.isNotEmpty()) {
            session.displayMaxRefreshRate = modes.maxOf { kotlin.math.round(it.refreshRate).toInt() }.coerceIn(30, 240)
        }

        val active = surfaceReady && !isInMultiWindowMode && session.state == Session.State.Running
        val hz = if (active && modes.isNotEmpty()) session.targetRefreshRate() else 0
        val mode = if (hz == 0) 0 else modes.minBy { kotlin.math.abs(it.refreshRate - hz) }.modeId
        val attrs = window.attributes
        if (attrs.preferredDisplayModeId != mode) {
            attrs.preferredDisplayModeId = mode
            window.attributes = attrs
        }

        val surface = screen.holder.surface
        if (surfaceReady && surface.isValid) {
            try {
                // This is interactive content. Zero clears the previous request on a live surface.
                if (Build.VERSION.SDK_INT >= 31) surface.setFrameRate(hz.toFloat(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,
                    Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS)
                else if (Build.VERSION.SDK_INT >= 30) surface.setFrameRate(hz.toFloat(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT)
            } catch (_: IllegalStateException) {
                // A replacement surface gets the current request in surfaceChanged.
            }
        }
    }

    /** A question for a permission is on the screen: the camera's, the microphone's, or that for the names of Wi-Fi networks. */
    private var asks = false

    /** A Windows program wants the camera for the first time. If nobody sees the app then, the question comes when it is seen again. */
    private var askedAt = 0L
    private var blocked: Dialog? = null

    private fun askForCamera() {
        if (!session.camera.asking || asks || !resumed) return
        asks = true
        askedAt = SystemClock.uptimeMillis()
        requestPermissions(arrayOf(Manifest.permission.CAMERA), CAMERA)
    }

    /** A Windows program records for the first time. It goes on meanwhile, with silence. */
    private fun askForMicrophone() {
        if (!session.microphone.asking || asks || !resumed) return
        asks = true
        askedAt = SystemClock.uptimeMillis()
        requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), MICROPHONE)
    }

    /** The user looks at the Wi-Fi networks in Windows. Android asks for the location then, so it is said first what for. */
    private fun askForNames() {
        if (!session.wifi.asking || asks || !resumed) return
        asks = true
        Ask(this, getString(R.string.wifi_title), getString(R.string.wifi_why), R.string.wifi_go_on, R.string.wifi_no, refused = { named(false) }) {
            askedAt = SystemClock.uptimeMillis()
            requestPermissions(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION), NAMES)
        }.show()
    }

    private fun named(yes: Boolean) {
        asks = false
        session.wifi.answered(yes)
        askForCamera()
        askForMicrophone()
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<String>, results: IntArray) {
        super.onRequestPermissionsResult(code, permissions, results)
        when (code) {
            CAMERA -> {
                asks = false
                // Without a result Android has not shown the question, as another one was there.
                if (results.isEmpty()) return
                val yes = results[0] == PackageManager.PERMISSION_GRANTED
                session.camera.answered(yes)
                if (!yes && unasked(Manifest.permission.CAMERA)) onlySettingsHelp(R.string.camera_blocked, R.string.camera_blocked_how)
                askForMicrophone()
                askForNames()
            }
            MICROPHONE -> {
                asks = false
                if (results.isEmpty()) return
                val yes = results[0] == PackageManager.PERMISSION_GRANTED
                session.microphone.answered(yes)
                if (!yes && unasked(Manifest.permission.RECORD_AUDIO)) onlySettingsHelp(R.string.microphone_blocked, R.string.microphone_blocked_how)
                askForCamera()
                askForNames()
            }
            // The user may allow the rough location only; that gives no names.
            NAMES -> {
                if (results.isEmpty()) {
                    asks = false
                    return
                }
                val yes = results.getOrNull(permissions.indexOf(Manifest.permission.ACCESS_FINE_LOCATION)) == PackageManager.PERMISSION_GRANTED
                named(yes)
                if (!yes && unasked(Manifest.permission.ACCESS_FINE_LOCATION)) onlySettingsHelp(R.string.wifi_blocked, R.string.wifi_blocked_how)
            }
            WEB_MEDIA -> {
                val req = pendingMediaPermission
                pendingMediaPermission = null
                if (req != null) {
                    val granted = mutableListOf<String>()
                    for (r in req.resources) {
                        val ok = when (r) {
                            PermissionRequest.RESOURCE_VIDEO_CAPTURE -> checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED
                            PermissionRequest.RESOURCE_AUDIO_CAPTURE -> checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
                            else -> true
                        }
                        if (ok) granted += r
                    }
                    if (granted.isNotEmpty()) req.grant(granted.toTypedArray()) else req.deny()
                }
            }
            WEB_GEO -> {
                val origin = pendingGeoOrigin
                val cb = pendingGeoCallback
                pendingGeoOrigin = null
                pendingGeoCallback = null
                if (origin != null && cb != null) {
                    val ok = results.getOrNull(permissions.indexOf(Manifest.permission.ACCESS_FINE_LOCATION)) == PackageManager.PERMISSION_GRANTED
                    cb.invoke(origin, ok, false)
                }
            }
            else -> {
                askForCamera()
                askForMicrophone()
                askForNames()
            }
        }
    }

    /** After two refusals Android answers "no" by itself, at once and without a question. Then only its settings help. */
    private fun unasked(permission: String) = SystemClock.uptimeMillis() - askedAt < 400 && !shouldShowRequestPermissionRationale(permission)

    private fun onlySettingsHelp(title: Int, how: Int) {
        if (isFinishing || blocked?.isShowing == true) return
        blocked = Ask(this, getString(title), getString(how), R.string.camera_blocked_open) {
            if (!settingsBarred()) startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))
        }.apply { show() }
    }

    /** Android has no type for a pack, so every file can be chosen. */
    private fun pick() {
        try {
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PACK)
        } catch (e: ActivityNotFoundException) {
            Toast.makeText(this, "$e", Toast.LENGTH_LONG).show()
        }
    }

    override fun onActivityResult(code: Int, result: Int, data: Intent?) {
        super.onActivityResult(code, result, data)
        if (code == WEB_FILE_CHOOSER) {
            val cb = webFileCallback
            webFileCallback = null
            if (cb != null) {
                val uris = mutableListOf<Uri>()
                if (result == RESULT_OK && data != null) {
                    val clip = data.clipData
                    if (clip != null) {
                        for (i in 0 until clip.itemCount) clip.getItemAt(i).uri?.let { uris += it }
                    } else {
                        data.data?.let { uris += it }
                    }
                }
                cb.onReceiveValue(if (uris.isEmpty()) null else uris.toTypedArray())
            }
            return
        }
        val pack = (if (code == PACK) data?.data else null) ?: return
        session.check(pack, wrong = { why ->
            if (!isFinishing && !isDestroyed) Ask(this, getString(R.string.pick), why, no = null).show()
        }) { session.take(pack) }
    }

    override fun onDestroy() {
        super.onDestroy()
        if (!::session.isInitialized) return // there is another page
        updater.onActivityDestroyed(this)
        // Android may end this page only after it has made the next one, as when the app is opened after an update: that one listens then.
        if (session.page === this) {
            session.page = null
            session.onState = {}
            session.onNewColors = {}
            session.onKeys = {}
            session.sensors.foreground(false)
            session.onSoundHint = {}
            session.onOpenWebApp = null
            session.onHideWebApp = null
            session.onWebAppBack = null
            session.onWebAppBounds = null
            session.onOpenStore = null
            session.camera.onAsk = {}
            session.microphone.onAsk = {}
            session.wifi.onAsk = {}
            session.wifi.onPanel = { false }
            session.openAndroidApp = {}
            session.onNewFrame = { _, _ -> }
        }
        chromiumDock.release()
        screen.release()
    }

    /** Windows gives its first picture, still a black one, within a second. If none comes, the page says what is waited for. */
    private val late = Runnable {
        black.visibility = View.GONE
        panel.visibility = View.VISIBLE
        panel.show(session.state)
        placeMenu()
    }

    private fun show(s: Session.State) {
        val boot = s == Session.State.Starting && !session.settingUp
        val closing = s == Session.State.Closing && session.showFarewell
        val fullscreen = boot || closing || s == Session.State.Running
        if (look.old()) pages()
        guide.show(s == Session.State.Limited)
        // Show the first frame immediately. During an orderly shutdown Windows keeps drawing
        // until its services exit, including its own goodbye screen.
        black.visibility = if (boot) View.VISIBLE else View.GONE
        root.removeCallbacks(late)
        if (boot) root.postDelayed(late, 3000)
        panel.visibility = if (fullscreen) View.GONE else View.VISIBLE
        if (!fullscreen) panel.show(s)
        Bars.dress(window, light = look.colors.light && !fullscreen)
        if (fullscreen || s == Session.State.Starting) screen.setResolution(session.sessionWidth, session.sessionHeight)
        Bars.hide(window, fullscreen)
        placeMenu()
        applyDisplayRefreshRate()
        updateCoherenceBounds()
        chromiumDock.refreshTheme()
        updateFpsHud()
        if (s is Session.State.Unpacking || closing) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    /** Keys of a keyboard. */
    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        val volume = when (e.keyCode) {
            KeyEvent.KEYCODE_VOLUME_UP -> 0xAF
            KeyEvent.KEYCODE_VOLUME_DOWN -> 0xAE
            KeyEvent.KEYCODE_VOLUME_MUTE -> 0xAD
            else -> 0
        }
        if (volume != 0) {
            val windows = session.state == Session.State.Running
            return windows && session.volume(volume, e.action == KeyEvent.ACTION_DOWN) || super.dispatchKeyEvent(e)
        }
        val code = when (e.keyCode) {
            KeyEvent.KEYCODE_ENTER -> 0x0D
            KeyEvent.KEYCODE_DEL -> 0x08
            KeyEvent.KEYCODE_TAB -> 0x09
            KeyEvent.KEYCODE_SPACE -> 0x20
            KeyEvent.KEYCODE_ESCAPE -> 0x1B
            KeyEvent.KEYCODE_META_LEFT -> 0x5B
            KeyEvent.KEYCODE_DPAD_LEFT -> 0x25
            KeyEvent.KEYCODE_DPAD_UP -> 0x26
            KeyEvent.KEYCODE_DPAD_RIGHT -> 0x27
            KeyEvent.KEYCODE_DPAD_DOWN -> 0x28
            KeyEvent.KEYCODE_NUMPAD_ENTER -> 0x0D
            KeyEvent.KEYCODE_FORWARD_DEL -> 0x2E
            KeyEvent.KEYCODE_MOVE_HOME -> 0x24
            KeyEvent.KEYCODE_MOVE_END -> 0x23
            KeyEvent.KEYCODE_PAGE_UP -> 0x21
            KeyEvent.KEYCODE_PAGE_DOWN -> 0x22
            KeyEvent.KEYCODE_CAPS_LOCK -> 0x14
            KeyEvent.KEYCODE_SHIFT_LEFT -> 0xA0
            KeyEvent.KEYCODE_SHIFT_RIGHT -> 0xA1
            KeyEvent.KEYCODE_CTRL_LEFT -> 0xA2
            KeyEvent.KEYCODE_CTRL_RIGHT -> 0xA3
            KeyEvent.KEYCODE_ALT_LEFT -> 0xA4
            KeyEvent.KEYCODE_ALT_RIGHT -> 0xA5
            KeyEvent.KEYCODE_SEMICOLON -> 0xBA
            KeyEvent.KEYCODE_EQUALS -> 0xBB
            KeyEvent.KEYCODE_COMMA -> 0xBC
            KeyEvent.KEYCODE_MINUS -> 0xBD
            KeyEvent.KEYCODE_PERIOD -> 0xBE
            KeyEvent.KEYCODE_SLASH -> 0xBF
            KeyEvent.KEYCODE_GRAVE -> 0xC0
            KeyEvent.KEYCODE_LEFT_BRACKET -> 0xDB
            KeyEvent.KEYCODE_BACKSLASH -> 0xDC
            KeyEvent.KEYCODE_RIGHT_BRACKET -> 0xDD
            KeyEvent.KEYCODE_APOSTROPHE -> 0xDE
            in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> 0x30 + e.keyCode - KeyEvent.KEYCODE_0
            in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z -> 0x41 + e.keyCode - KeyEvent.KEYCODE_A
            else -> return super.dispatchKeyEvent(e)
        }
        val link = session.link
        if (link == null || session.state != Session.State.Running) return super.dispatchKeyEvent(e)
        if (e.action == KeyEvent.ACTION_DOWN || e.action == KeyEvent.ACTION_UP) link.key(code, e.action == KeyEvent.ACTION_DOWN)
        return true
    }

    /** Android's Back goes to QuickDock / Chromium first, then Windows' Back button. */
    private fun back() {
        if (::quickDock.isInitialized && quickDock.isShowing) {
            quickDock.hide()
            return
        }
        if (::chromiumDock.isInitialized && chromiumDock.isShowing) {
            chromiumDock.handleBack()
            return
        }
        val link = session.link
        if (link != null && session.state == Session.State.Running) {
            link.key(0xA6, true) // VK_BROWSER_BACK
            link.key(0xA6, false)
        } else {
            moveTaskToBack(true)
        }
    }

    @Deprecated("Only called before Android 13")
    override fun onBackPressed() = back()

    companion object {
        const val EXTRA_OPEN_WEBAPP = "windroid10m_open_webapp"
        const val EXTRA_OPEN_URL = "windroid10m_open_url"
        const val EXTRA_OPEN_DOCK = "windroid10m_open_dock"

        /** The number of the question for the camera; 1 is the one for notifications. */
        private const val CAMERA = 2

        /** The one for the names of Wi-Fi networks. */
        private const val NAMES = 3

        /** An app that is gone again after so long has not been left by its user. */
        const val AT_ONCE_MS = 1500L

        /** What Windows says for its tile "App Settings", which is none of Android's apps (nt/android.cpp). */
        const val APP_SETTINGS = "settings"

        /** The one for a file. */
        const val PACK = 4

        /** The one for the microphone. */
        const val MICROPHONE = 5

        private const val WEB_FILE_CHOOSER = 6
        private const val WEB_MEDIA = 7
        private const val WEB_GEO = 8
    }
}
