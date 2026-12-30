package run.w10m.app

import android.Manifest
import android.app.Activity
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.provider.Settings
import android.view.Display
import android.view.Gravity
import android.view.KeyEvent
import android.view.Surface
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowInsets
import android.view.WindowInsetsController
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

/** The screen of Windows; before it is there, how far it is; and the Menu button over both. */
class MainActivity : Activity() {
    private lateinit var session: Session
    private lateinit var updater: AppUpdater
    private lateinit var screen: Screen
    private lateinit var root: FrameLayout
    private lateinit var chromeLayer: FrameLayout
    private lateinit var chromiumDock: ChromiumDockOverlay
    private lateinit var quickDock: QuickDockSheet
    private lateinit var panel: Panel

    /** The same in black: Windows starts in black whatever its colours are, and nothing is to flash before that. */
    private lateinit var black: Panel
    private lateinit var dark: Look
    private lateinit var guide: Guide
    private lateinit var menu: ImageView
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
        session = Session.get(this)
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
                window.insetsController?.apply {
                    if (session.state == Session.State.Running) hide(WindowInsets.Type.systemBars())
                    else show(WindowInsets.Type.systemBars())
                }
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
        root = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
            addView(screen, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.CENTER))
            addView(chromeLayer, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            addView(chromiumDock, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            addView(quickDock, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
            setOnApplyWindowInsetsListener { _, insets ->
                bars = insets.getInsetsIgnoringVisibility(WindowInsets.Type.statusBars() or WindowInsets.Type.displayCutout()).top
                placeMenu()
                insets
            }
        }
        screen.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            placeMenu()
            updateCoherenceBounds()
        }
        setContentView(root)
        pages()
        window.insetsController?.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE

        session.page = this
        screen.onSeen = { yes ->
            if (yes) applyDisplayRefreshRate()
            // The page before this one can lose its surface after this one has got its own; Windows would stop drawing.
            if (session.page === this) session.seen(yes)
        }
        screen.onTouch = { ms, fingers -> session.link?.touch(ms, fingers) }
        session.onNewFrame = { f, part ->
            screen.show(f, part)
            if (session.windows.showFps) countHudFrame()
        }
        session.frame?.let { screen.show(it) }
        session.onState = ::show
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
                Sound.Hint.ANDROID_IS_SILENT -> R.string.sound_android_is_silent
                Sound.Hint.ANOTHER_APP_PLAYS -> R.string.sound_another_app_plays
                Sound.Hint.NO_STREAM -> R.string.sound_no_stream
            }
            runOnUiThread { Toast.makeText(this, text, Toast.LENGTH_LONG).show() }
        }
        session.camera.onAsk = ::askForCamera
        session.wifi.onAsk = ::askForNames
        applyDisplayRefreshRate()
        updateFpsHud()
        show(session.state)
        handleLaunchExtras(intent)

        // For apps that target 36 Android 16 calls nothing else.
        if (Build.VERSION.SDK_INT >= 33) onBackInvokedDispatcher.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, ::back)
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 1)
        }
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleLaunchExtras(intent)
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
        dark = Look(this, look.colors.copy(light = false))
        panel = Panel(this, look, session, ::pick) { settings(SettingsActivity.LOGS) }
        black = Panel(this, dark, session, ::pick) { settings(SettingsActivity.LOGS) }
        guide = Guide(this, look, session.windows.limit, start = { session.start() }, despite = { session.startDespite() })
        menu = look.iconButton(R.drawable.ic_settings, R.string.menu) { settings(null) }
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
        root.requestApplyInsets()
        Look.bars(this)
        updateFpsHud()
    }

    private fun settings(page: String?) =
        startActivity(Intent(this, SettingsActivity::class.java).putExtra(SettingsActivity.FROM_WINDOWS, true).putExtra(SettingsActivity.PAGE, page))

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
            chromiumDock.setCoherenceFrame(true, screen.left, screen.top + topPx, screen.width, h)
        } else {
            chromiumDock.setCoherenceFrame(false, 0, 0, root.width, root.height)
        }
    }

    /** Android's bar at the top, or what the camera takes of the screen there. */
    private var bars = 0

    /** Beside Windows, where the phone's screen is longer than that of Windows; over it, and hardly to be seen, where it is not. */
    private fun placeMenu() {
        val windows = session.state == Session.State.Running
        val on = if (session.state == Session.State.Starting) dark else look
        val free = (root.height - screen.height) / 2
        val beside = free >= look.epx(40)
        // Below the camera, if that is in the corner's height and there is room.
        val menuY = (if (!windows) bars else if (beside) maxOf((free - look.epx(48)) / 2, minOf(bars, free - look.epx(48))) else 0).toFloat()
        menu.translationY = menuY
        dockBtn.translationY = menuY
        fpsBadge.translationY = menuY
        // It is white on black there, whatever Windows' colours are: what is beside Windows' screen is black.
        val fgTint = if (!windows) on.fore else if (beside) 0xBFFFFFFF.toInt() else Color.WHITE
        menu.imageTintList = ColorStateList.valueOf(fgTint)
        menu.background = look.pressed(ColorDrawable(if (windows && !beside) 0x66000000 else 0), if (windows) 0x33FFFFFF else on.part(0.2f))
        menu.alpha = if (windows && !beside) 0.5f else 1f
        dockBtn.setTextColor(fgTint)
        dockBtn.background = look.pressed(ColorDrawable(if (windows && !beside) 0x66000000 else 0), if (windows) 0x33FFFFFF else on.part(0.2f))
        dockBtn.alpha = if (windows && !beside) 0.65f else 1f
    }

    private var resumed = false

    override fun onPause() {
        super.onPause()
        resumed = false
        updater.onActivityPaused(this)
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        applyDisplayRefreshRate()
        updateFpsHud()
        guide.look()
        askForCamera()
        askForNames()
        if (session.state == Session.State.Running) {
            ClipboardSync.pushAndroidToWindows(this, session)
        }
        updater.onActivityResumed(this)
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

    /** Detects the display's max refresh rate and requests the matching high-refresh display mode & Surface rate. */
    private fun applyDisplayRefreshRate() {
        val d: Display = display ?: return
        val current = d.mode ?: return
        val sameSize = d.supportedModes.filter {
            it.physicalWidth == current.physicalWidth && it.physicalHeight == current.physicalHeight
        }.ifEmpty { listOf(current) }
        val maxHz = sameSize.maxOf { kotlin.math.round(it.refreshRate).toInt() }.coerceIn(30, 240)
        session.displayMaxRefreshRate = maxHz
        val targetHz = session.targetRefreshRate()
        val chosen = sameSize.minByOrNull { kotlin.math.abs(it.refreshRate - targetHz) } ?: current
        if (window.attributes.preferredDisplayModeId != chosen.modeId) {
            window.attributes = window.attributes.apply { preferredDisplayModeId = chosen.modeId }
        }
        val surface = screen.holder.surface
        if (surface != null && surface.isValid) {
            runCatching {
                surface.setFrameRate(
                    targetHz.toFloat(),
                    Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                    Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS,
                )
            }
        }
    }

    /** A question for a permission is on the screen: the camera's, or that for the names of Wi-Fi networks. */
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
                askForNames()
            }
        }
    }

    /** After two refusals Android answers "no" by itself, at once and without a question. Then only its settings help. */
    private fun unasked(permission: String) = SystemClock.uptimeMillis() - askedAt < 400 && !shouldShowRequestPermissionRationale(permission)

    private fun onlySettingsHelp(title: Int, how: Int) {
        if (isFinishing || blocked?.isShowing == true) return
        blocked = Ask(this, getString(title), getString(how), R.string.camera_blocked_open) {
            startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))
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
        updater.onActivityDestroyed(this)
        // Android may end this page only after it has made the next one, as when the app is opened after an update: that one listens then.
        if (session.page === this) {
            session.page = null
            session.onState = {}
            session.onNewColors = {}
            session.onSoundHint = {}
            session.onOpenWebApp = null
            session.onHideWebApp = null
            session.onWebAppBack = null
            session.onWebAppBounds = null
            session.onOpenStore = null
            session.camera.onAsk = {}
            session.wifi.onAsk = {}
            session.onNewFrame = { _, _ -> }
        }
        chromiumDock.release()
        screen.release()
    }

    private fun show(s: Session.State) {
        val windows = s == Session.State.Running
        if (look.old()) pages()
        guide.show(s == Session.State.Limited)
        for (p in listOf(panel, black)) {
            p.animate().cancel()
            val here = if (s == Session.State.Starting) black else panel
            if (windows && p.visibility == View.VISIBLE) {
                p.animate().alpha(0f).setDuration(300).withEndAction { p.visibility = View.GONE }
            } else {
                p.alpha = 1f
                p.visibility = if (!windows && p === here) View.VISIBLE else View.GONE
                if (p.visibility == View.VISIBLE) p.show(s)
            }
        }
        Look.dress(this, light = look.colors.light && s != Session.State.Starting)
        // Windows has the whole screen; the time and the battery stay to be seen for who waits for a download.
        window.insetsController?.apply { if (windows) hide(WindowInsets.Type.systemBars()) else show(WindowInsets.Type.systemBars()) }
        placeMenu()
        updateCoherenceBounds()
        chromiumDock.refreshTheme()
        updateFpsHud()
        if (s is Session.State.Unpacking) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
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

        /** The one for a file. */
        private const val PACK = 4

        private const val WEB_FILE_CHOOSER = 5
        private const val WEB_MEDIA = 6
        private const val WEB_GEO = 7
    }
}
