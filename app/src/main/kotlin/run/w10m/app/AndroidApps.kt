package run.w10m.app

import android.app.Activity
import android.app.ActivityOptions
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.content.pm.LauncherActivityInfo
import android.content.pm.LauncherApps
import android.content.pm.PackageManager
import android.os.Build
import android.os.FileObserver
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.UserHandle
import android.util.Log
import android.widget.Toast
import android.window.SplashScreen
import java.io.File
import java.io.IOException
import java.text.Collator
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Future

/**
 * The phone's Android apps in Windows' list: which ones, that Windows has them as they are now, and that Android opens the one that is
 * tapped there. How and why so: docs/research/12-android-apps.md. For the main thread, unless something says otherwise.
 */
class AndroidApps(private val context: Context, private val session: Session) {
    /** [key]: the package; and with its class behind a slash, a further entry that the same package has in Android's launcher. */
    class PhoneApp(val key: String, val name: String, val info: LauncherActivityInfo)

    sealed interface State {
        /** Windows lists what was chosen. */
        data object Fresh : State
        /** It will, once it runs and has set itself up. */
        data object Later : State
        data class Working(val done: Float?) : State
        data class Failed(val why: String) : State
    }

    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor { Thread(it, "android-apps") }
    private val launcher = context.getSystemService(LauncherApps::class.java)
    private val me = Process.myUserHandle()

    // ── What the user has chosen ────────────────────────────────────────────

    private val choices = context.getSharedPreferences("android_apps", Context.MODE_PRIVATE)

    var on: Boolean
        get() = choices.getBoolean("on", false)
        set(yes) = change { putBoolean("on", yes) }

    /** Whether an app that is installed later is listed without being asked for. */
    var addNew: Boolean
        get() = choices.getBoolean("add_new", true)
        set(yes) = choices.edit().putBoolean("add_new", yes).apply()

    /** Each app on the colour of its own icon, or on Windows' accent as Windows' own are. */
    var ownColours: Boolean
        get() = choices.getBoolean("own_colours", true)
        set(yes) = change { putBoolean("own_colours", yes) }

    /** The keys of the chosen ones, and of all that there have been so far: who is not among those is new. */
    private fun chosen(): Set<String> = choices.getStringSet("chosen", null).orEmpty()
    private fun known(): Set<String> = choices.getStringSet("known", null).orEmpty()

    fun has(app: PhoneApp) = app.key in chosen()

    fun choose(apps: Collection<PhoneApp>, yes: Boolean) = change {
        val keys = apps.map { it.key }
        putStringSet("chosen", if (yes) chosen() + keys else chosen() - keys.toSet())
    }

    /** The user goes on choosing for a while: Windows takes some seconds for each time. */
    private fun change(what: android.content.SharedPreferences.Editor.() -> Unit) {
        synchronized(choices) { choices.edit().apply(what).apply() }
        soon(2500)
    }

    /** On any thread. */
    private fun meet(apps: List<PhoneApp>) = synchronized(choices) {
        val known = known()
        val new = apps.map { it.key }.filter { it !in known }
        if (new.isEmpty()) return@synchronized
        choices.edit().putStringSet("known", known + new).apply { if (addNew || known.isEmpty()) putStringSet("chosen", chosen() + new) }.apply()
    }

    /** What Android's launcher shows, but for this app. On any thread but the main one: it reads each app's name. */
    fun phoneApps(): List<PhoneApp> {
        val names = Collator.getInstance()
        return launcher.getActivityList(null, me).groupBy { it.componentName.packageName }.filterKeys { it != context.packageName }.flatMap { (name, all) ->
            val first = if (all.size == 1) all[0] else first(name).let { c -> all.find { it.componentName == c } } ?: all[0]
            all.map { PhoneApp(if (it === first) name else "$name/${it.componentName.className}", AppPackages.name(it.label).ifEmpty { name }, it) }
        }.also(::meet).sortedWith { a, b -> names.compare(a.name, b.name) }
    }

    private fun first(name: String): ComponentName? = context.packageManager.getLaunchIntentForPackage(name)?.component

    /** Not kept, for an update of the app can have given it another one. */
    private fun component(key: String): ComponentName? {
        val name = key.substringBefore('/')
        val part = key.substringAfter('/', "")
        val all = launcher.getActivityList(name, me).map { it.componentName }
        return if (part.isEmpty()) first(name)?.takeIf { it in all } ?: all.firstOrNull() else all.find { it.className == part }
    }

    // ── An app is tapped in Windows ─────────────────────────────────────────

    /** Opens it over Windows. [id]: of its entry in Windows' list. [inside]: as a part of WinDroid's own task. Whether Android did. */
    fun open(page: Activity, id: String, inside: Boolean = false): Boolean {
        val what = chosen().find { Listed.id(it) == id }?.let(::component)
        if (what != null) return open(page, what, inside)
        Toast.makeText(context, R.string.android_app_gone, Toast.LENGTH_LONG).show()
        sync()
        return false
    }

    /** Whether the app can be a part of another one's task. The others insist on a task of their own, and Android opens none while one is pinned. */
    fun fitsInside(id: String): Boolean {
        val what = chosen().find { Listed.id(it) == id }?.let(::component) ?: return false
        val info = try {
            context.packageManager.getActivityInfo(what, 0)
        } catch (_: PackageManager.NameNotFoundException) {
            return false
        }
        return (info.launchMode == ActivityInfo.LAUNCH_MULTIPLE || info.launchMode == ActivityInfo.LAUNCH_SINGLE_TOP) &&
            (info.documentLaunchMode == ActivityInfo.DOCUMENT_LAUNCH_NONE || info.documentLaunchMode == ActivityInfo.DOCUMENT_LAUNCH_NEVER)
    }

    fun open(page: Activity, what: ComponentName, inside: Boolean = false): Boolean {
        val intent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(what)
            .addFlags(if (inside) 0 else Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED)
            // Android would push it in from the side while Windows' list goes and comes back behind it. Without that the app's page is there
            // about 0.1 s after the tap.
            .addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION)
        val options = ActivityOptions.makeBasic()
        // And no page with the app's icon before it, where Android can be told so: only its colour.
        if (Build.VERSION.SDK_INT >= 33) options.setSplashScreenStyle(SplashScreen.SPLASH_SCREEN_STYLE_SOLID_COLOR)
        try {
            page.startActivity(intent, options.toBundle())
            return true
        } catch (e: RuntimeException) { // it was just taken away, or the phone's owner has locked it
            Log.i(Session.TAG, "android app $what", e)
            Toast.makeText(context, R.string.android_app_gone, Toast.LENGTH_LONG).show()
            return false
        }
    }

    // ── Windows is told ─────────────────────────────────────────────────────

    var state: State = State.Fresh
        private set
    private val watchers = LinkedHashSet<(State) -> Unit>()

    fun watch(watcher: (State) -> Unit) {
        watchers += watcher
        watcher(state)
    }

    fun unwatch(watcher: (State) -> Unit) {
        watchers -= watcher
    }

    private fun become(s: State) {
        if (s == state) return
        state = s
        watchers.toList().forEach { it(s) }
    }

    private var busy = false
    private var again = false
    private val sync = Runnable { sync() }

    fun soon(ms: Long) {
        main.removeCallbacks(sync)
        main.postDelayed(sync, ms)
    }

    /** Whatever has changed since: the apps, their names and pictures, the choice, or what Windows has of it. */
    fun sync() {
        main.removeCallbacks(sync)
        if (busy) {
            again = true
            return
        }
        look()
        if (session.state != Session.State.Running || session.settingUp) return become(if (on || state != State.Fresh) State.Later else State.Fresh)
        val link = session.link
        busy = true
        worker.execute {
            val end = try {
                Result.success(bring { link === session.link && session.state == Session.State.Running })
            } catch (e: Exception) {
                Log.i(Session.TAG, "android apps", e)
                Result.failure(e)
            }
            main.post {
                busy = false
                become(end.fold({ State.Fresh }) { if (it is Off) State.Later else State.Failed(it.message ?: "$it") })
                if (end.getOrDefault(false)) Toast.makeText(context, R.string.android_apps_back, Toast.LENGTH_LONG).show()
                look()
                if (again) {
                    again = false
                    sync()
                }
            }
        }
    }

    /** Windows was turned off meanwhile. The next one goes on with it. */
    private class Off : IOException()

    private fun working(done: Float?) = main.post { if (busy) become(State.Working(done)) }

    /** On the worker. Whether Windows had lost some that it had: the user has uninstalled one there, and with it goes its whole package. */
    private fun bring(alive: () -> Boolean): Boolean {
        val began = System.nanoTime()
        val packages = AppPackages(session.windows.drive)
        var state = packages.read()
        if (!on && state.isEmpty() && packages.versions().isEmpty()) return false
        val made = ConcurrentHashMap<String, ByteArray>()
        val want = if (on) listed(packages, state, made) else emptyList()
        val drawn = System.nanoTime()
        val lost = packages.versions().let { v -> state.any { it.there && it.version !in v[it.number].orEmpty() } }
        var most = AppPackages.MOST
        var swap = false
        // Up to 0.8.1-beta3 there were ten, which left no place for a newer version of anything. The smallest go, and the others take their apps.
        if (state.size > most) state = state.sortedByDescending { it.apps.size }.take(most)
        while (true) {
            val has = packages.versions()
            val changed = ArrayList<Group>()
            // Those that are listed already come first where there is not enough room for all.
            val listed = state.flatMapTo(HashSet()) { g -> g.apps.map { it.key } }
            val fit = want.sortedBy { it.key !in listed }.take(most * AppPackages.FULL)
            val next = AppPackages.arrange(state, fit, most).filter { it.apps.isNotEmpty() }.map { g ->
                val was = state.find { it.number == g.number }
                val all = has[g.number].orEmpty()
                val same = was != null && was.apps.size == g.apps.size && was.apps.zip(g.apps).all { (a, b) -> a.looksLike(b) }
                if (same && was!!.version in all) return@map g.copy(there = true)
                // A version that Windows has, or has had, it takes only after the package was removed, and pinned tiles with it.
                g.copy(version = maxOf(was?.version ?: 0, all.maxOrNull() ?: 0) + 1, there = false).also { changed += it }
            }
            // What Windows would not take in the place of what it has goes first.
            val swapped = changed.filter { g -> g.number in has && (swap || state.find { it.number == g.number }?.let { AppPackages.tooMuch(it, g) } == true) }
            val gone = (has.keys.filter { n -> next.none { it.number == n } } + swapped.map { it.number }).map { Group.NAME + it }
            if (changed.isNotEmpty() || gone.isNotEmpty()) {
                changed.forEach { packages.write(it, made) }
                packages.write(next)
                // Another language or another colour for all: some seconds without Start are better than half of the old ones in it.
                val before = state.flatMap { it.apps }.associateBy { it.key }
                val anew = next.flatMap { it.apps }.count { a -> before[a.key]?.looksLike(a) == false } > want.size / 4
                val results = register(changed.associate { packages.windowsPath(it) to it.apps.size }, gone, anew, alive)
                val failed = changed.filter { (results[packages.windowsPath(it)] ?: GAVE_UP) < 0 }
                state = next.map { it.copy(there = it !in failed) }
                packages.write(state)
                Log.i(Session.TAG, "android apps: ${fit.size} of ${want.size} in ${next.size} packages, ${changed.size} new and ${gone.size} removed, ${failed.size} failed; " +
                    "pictures ${(drawn - began) / 1_000_000} ms, Windows ${(System.nanoTime() - drawn) / 1_000_000} ms")
                if (failed.isNotEmpty()) {
                    val why = results[packages.windowsPath(failed[0])] ?: GAVE_UP
                    if (why == NOT_ALLOWED) throw IOException(context.getString(R.string.android_apps_not_allowed))
                    if (why != TOO_MANY) throw IOException(context.getString(R.string.android_apps_refused, "0x%08X".format(why)))
                    // The user has installed that many of their own. Then Windows takes no newer version of what it has either, until there
                    // is a place: the smallest of our packages gives its own, and the others take its apps.
                    val there = packages.versions().keys
                    val rest = state.filter { it.number in there }.sortedByDescending { it.apps.size }
                    if (rest.isEmpty() || swap) throw IOException(context.getString(R.string.android_apps_too_many))
                    swap = rest.size == 1
                    state = if (swap) rest else rest.dropLast(1)
                    most = state.size
                    continue
                }
            }
            if (changed.isEmpty() && next != state) packages.write(next)
            packages.tidy(next)
            if (fit.size < want.size) throw IOException(context.getString(R.string.android_apps_some, fit.size, want.size))
            return lost
        }
    }

    /** The chosen ones with their names and pictures; those that have not changed are not drawn again. */
    private fun listed(packages: AppPackages, state: List<Group>, made: MutableMap<String, ByteArray>): List<Listed> {
        val apps = phoneApps().let { all -> chosen().let { c -> all.filter { it.key in c } } }
        val before = state.flatMap { g -> g.apps.map { it.key to (g to it) } }.toMap()
        val own = ownColours
        val pool = Executors.newFixedThreadPool(DRAWERS)
        try {
            var done = 0
            return apps.map { app ->
                pool.submit<Listed?> {
                    val changed = runCatching { context.packageManager.getPackageInfo(app.info.componentName.packageName, 0).lastUpdateTime }.getOrDefault(0)
                    val stamp = "${AppIcon.VERSION}.${Build.VERSION.SDK_INT}.${if (own) "own" else "accent"}.$changed"
                    before[app.key]?.let { (g, had) -> if (had.stamp == stamp && packages.has(g, had)) return@submit had.copy(name = app.name) }
                    val icon = try {
                        AppIcon.of(app.info)
                    } catch (e: Exception) { // whatever an app may have for an icon
                        Log.i(Session.TAG, "the icon of ${app.key}", e)
                        AppIcon.of(context.packageManager.defaultActivityIcon)
                    }
                    fun keep(p: AppIcon.Picture) = AppPackages.pictureName(p.bytes, p.ends).also { made[it] = p.bytes }
                    Listed(app.key, app.name, keep(icon.small), keep(icon.tile), keep(icon.wide), if (own && icon.plate != null) "#%06X".format(icon.plate) else "transparent", stamp)
                }
            }.mapNotNull { f: Future<Listed?> -> f.get().also { if (made.isNotEmpty()) working(DRAWN * ++done / apps.size) } }
        } finally {
            pool.shutdown()
        }
    }

    /**
     * Has setup.exe register the folders, which hold so many apps each, and remove the packages. What became of each folder: Windows'
     * error, or nothing below 0.
     */
    private fun register(folders: Map<String, Int>, gone: List<String>, anew: Boolean, alive: () -> Boolean): Map<String, Int> {
        val status = AppInstaller.statusDir(context)
        status.listFiles().orEmpty().forEach { if (it.name.startsWith(JOB)) it.delete() }
        val id = JOB + System.currentTimeMillis().toString(36)
        val job = File(AppInstaller.queueDir(context), "$id.job")
        val text = "id=$id\nmode=android\nloose=${folders.keys.joinToString("|")}\npkg_name=${gone.joinToString("|")}\n" +
            "product_id=${gone.joinToString("|") { Group.product(it) }}\n${if (anew) "anew=1\n" else ""}"
        File(job.path + ".new").run {
            writeText(text)
            if (!renameTo(job)) throw IOException("$job")
        }
        main.post { session.triggerInstallQueue() }
        val answer = File(status, "$id.txt")
        val all = folders.values.sum() + gone.size
        var said = ""
        var since = System.nanoTime()
        while (true) {
            Thread.sleep(200)
            val now = runCatching { answer.readText() }.getOrDefault("")
            if (now != said) {
                said = now
                since = System.nanoTime()
            }
            val lines = said.lines().associate { it.substringBefore('=') to it.substringAfter('=', "") }
            val results = lines["message"].orEmpty().split('|').filter { it.contains(':') }.associate { it.substringBeforeLast(':') to (it.substringAfterLast(':').toLongOrNull(16)?.toInt() ?: GAVE_UP) }
            working(DRAWN + (1 - DRAWN) * results.keys.sumOf { folders[it] ?: 1 } / maxOf(1, all))
            if (lines["state"] == "done" || lines["state"] == "error") {
                answer.delete()
                if (ENDING in results.values) throw Off()
                return results
            }
            if (!alive()) {
                job.delete()
                throw Off()
            }
            if (System.nanoTime() - since > PATIENCE) {
                job.delete()
                throw IOException(context.getString(R.string.android_apps_refused, "0x%08X".format(GAVE_UP)))
            }
        }
    }

    // ── What changes by itself ──────────────────────────────────────────────

    private val phone = object : LauncherApps.Callback() {
        override fun onPackageRemoved(name: String?, user: UserHandle?) = changed(user)
        override fun onPackageAdded(name: String?, user: UserHandle?) = changed(user)
        override fun onPackageChanged(name: String?, user: UserHandle?) = changed(user)
        override fun onPackagesAvailable(names: Array<out String>?, user: UserHandle?, replacing: Boolean) = changed(user)
        override fun onPackagesUnavailable(names: Array<out String>?, user: UserHandle?, replacing: Boolean) = changed(user)

        // Several come at once when an app is updated, and the store updates many.
        private fun changed(user: UserHandle?) {
            if (user == me) soon(3000)
        }
    }
    private var looks = false
    private var uninstalls: FileObserver? = null

    /** Whoever is off hears nothing. */
    private fun look() {
        if (on != looks) {
            looks = on
            if (on) launcher.registerCallback(phone, main) else launcher.unregisterCallback(phone)
        }
        if (!on || session.state != Session.State.Running) {
            uninstalls?.stopWatching()
            uninstalls = null
        } else if (uninstalls == null) {
            val dir = AppPackages(session.windows.drive).installed ?: return
            @Suppress("DEPRECATION") // the way that Android 8 and 9 have as well
            uninstalls = object : FileObserver(dir.path, DELETE or MOVED_FROM) {
                // Also when Windows has put a newer version in the place of one: then there is nothing to do.
                override fun onEvent(event: Int, name: String?) {
                    if (name?.startsWith(Group.NAME, ignoreCase = true) == true) main.post { if (!busy) soon(4000) }
                }
            }.apply { startWatching() }
        }
    }

    private companion object {
        /** The names of the jobs for setup.exe. */
        const val JOB = "android-"
        const val DRAWERS = 4

        /** So much of the line of progress is for the pictures. */
        const val DRAWN = 0.3f

        /** ERROR_INSTALL_... for more packages of developers than Windows allows, and one of our own: setup.exe says nothing any more. */
        const val TOO_MANY = 0x80073D11.toInt()

        /** The user has turned off developer mode in Windows' settings. */
        private const val NOT_ALLOWED = 0x80073CFF.toInt()
        const val GAVE_UP = 0x800705B4.toInt()

        /** ERROR_SHUTDOWN_IN_PROGRESS: Windows is being turned off. */
        const val ENDING = 0x8007045B.toInt()

        /** setup.exe waits for Windows for two minutes itself. */
        const val PATIENCE = 200_000_000_000L
    }
}
