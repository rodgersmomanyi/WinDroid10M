package tech.rtmhd.windroid10m.store

import android.content.Context
import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import run.w10m.app.AppInstaller
import run.w10m.app.Session
import run.w10m.app.Windows
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import java.util.concurrent.Executors

/**
 * On-device 1-tap downloader & sideload provisioner for featured native W10M apps:
 *  - Gecko 155 (`Computershik73/gecko-w10m` GitHub Release)
 *  - Live Store (`https://store.live.net.co/app/580`, fresh signed CDN URL)
 *
 * Downloads directly on-device into `C:\Data\Users\Public\Downloads` and dispatches
 * through [AppInstaller.prepareAndQueue]; never bundles third-party binaries in the APK.
 */
object NativeAppProvisioner {
    private const val GECKO_API = "https://api.github.com/repos/Computershik73/gecko-w10m/releases/latest"
    private const val LIVESTORE_PAGE = "https://store.live.net.co/app/580"
    private const val USER_AGENT = "WinDroid10M/0.8"

    private val pool = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())

    fun installGecko155(context: Context, onStatus: (text: String, busy: Boolean) -> Unit) {
        val appCtx = context.applicationContext
        val post: (String, Boolean) -> Unit = { msg, busy -> main.post { onStatus(msg, busy) } }
        pool.execute {
            try {
                val dlDir = requireDownloadsDir(appCtx)
                post("Checking latest Gecko release…", true)
                val releaseJson = JSONObject(fetchText(GECKO_API))
                val tag = releaseJson.optString("tag_name", "latest")
                val assets = releaseJson.optJSONArray("assets")
                    ?: throw IOException("No release assets found for Gecko ($tag)")

                var certUrl: String? = null
                var certName = "Gecko.cer"
                var certSize = 0L
                var appxUrl: String? = null
                var appxName = "Gecko_ARM.appx"
                var appxSize = 0L

                for (i in 0 until assets.length()) {
                    val a = assets.getJSONObject(i)
                    val name = a.optString("name")
                    val lower = name.lowercase(Locale.US)
                    val url = a.optString("browser_download_url")
                    val size = a.optLong("size", 0L)
                    if (lower.endsWith(".cer")) {
                        certUrl = url; certName = name; certSize = size
                    } else if (lower.endsWith("_arm.appx") || (lower.endsWith(".appx") && lower.contains("gecko"))) {
                        appxUrl = url; appxName = name; appxSize = size
                    }
                }
                if (appxUrl.isNullOrBlank()) throw IOException("No ARM .appx found in Gecko $tag")

                val certFile = if (!certUrl.isNullOrBlank()) {
                    val target = File(dlDir, certName)
                    if (!target.isFile || (certSize > 0 && target.length() != certSize)) {
                        post("Downloading $certName…", true)
                        downloadFile(certUrl, target) { pct -> post("Downloading $certName… $pct%", true) }
                    }
                    target
                } else null

                val appxFile = File(dlDir, appxName)
                if (!appxFile.isFile || (appxSize > 0 && appxFile.length() != appxSize)) {
                    post("Downloading $appxName ($tag)…", true)
                    downloadFile(appxUrl, appxFile) { pct -> post("Downloading $appxName… $pct%", true) }
                }

                post("Queuing Gecko $tag for W10M install…", true)
                val jobId = AppInstaller.prepareAndQueue(
                    context = appCtx,
                    sourceFile = appxFile,
                    mode = AppInstaller.Mode.AUTO,
                    extraCert = certFile,
                )
                pollJob(appCtx, jobId, "Gecko $tag", isLiveStore = false, post)
            } catch (e: Exception) {
                post("Failed: ${e.message ?: e.javaClass.simpleName}", false)
            }
        }
    }

    fun installLiveStore(context: Context, onStatus: (text: String, busy: Boolean) -> Unit) {
        val appCtx = context.applicationContext
        val post: (String, Boolean) -> Unit = { msg, busy -> main.post { onStatus(msg, busy) } }
        pool.execute {
            try {
                val dlDir = requireDownloadsDir(appCtx)
                post("Fetching fresh Live Store link…", true)
                val html = fetchText(LIVESTORE_PAGE)
                val match = Regex("""https://[^"\s'<>]+\.appxbundle[^"\s'<>]*""", RegexOption.IGNORE_CASE)
                    .find(html)
                    ?: throw IOException("Could not find .appxbundle download URL on store.live.net.co")
                val bundleUrl = match.value.replace("&amp;", "&")
                val target = File(dlDir, "LiveStore-Ammonium.appxbundle")

                post("Downloading Live Store bundle…", true)
                downloadFile(bundleUrl, target) { pct -> post("Downloading Live Store… $pct%", true) }

                post("Queuing Live Store (loose dev mode)…", true)
                val jobId = AppInstaller.prepareAndQueue(
                    context = appCtx,
                    sourceFile = target,
                    mode = AppInstaller.Mode.LOOSE_DEV,
                )
                pollJob(appCtx, jobId, "Live Store", isLiveStore = true, post)
            } catch (e: Exception) {
                post("Failed: ${e.message ?: e.javaClass.simpleName}", false)
            }
        }
    }

    private fun requireDownloadsDir(context: Context): File {
        val drive = Windows(context).drive
        if (!drive.isDirectory) {
            throw IOException("Windows drive is not unpacked yet — boot Windows 10 Mobile first.")
        }
        return File(drive, "Data/Users/Public/Downloads").apply { mkdirs() }
    }

    private fun pollJob(
        context: Context,
        jobId: String,
        label: String,
        isLiveStore: Boolean,
        post: (String, Boolean) -> Unit,
    ) {
        val session = Session.get(context)
        if (session.state != Session.State.Running) {
            post("$label queued — boot Windows 10 Mobile to finish installing.", false)
            return
        }
        session.triggerInstallQueue()
        val deadline = System.currentTimeMillis() + 90_000L
        while (System.currentTimeMillis() < deadline) {
            val st = AppInstaller.readStatus(context, jobId)
            if (st != null) {
                when (st.state.lowercase(Locale.US)) {
                    "ok", "done", "installed", "succeeded", "success" -> {
                        post("$label installed! Check W10M App List.", false)
                        return
                    }
                    "failed", "error" -> {
                        val hr = st.hr.lowercase(Locale.US)
                        val hint = if (isLiveStore && hr == "0x80073cf3") {
                            " Missing Microsoft.NET.Native.Framework.1.7 / Runtime.1.7 ARM — install them first or tap Open Web Store."
                        } else {
                            " ${AppInstaller.explainError(context, st)}"
                        }
                        post("$label failed (${st.hr}): ${st.message}$hint".trim(), false)
                        return
                    }
                    else -> {
                        val detail = st.message.ifBlank { st.step }
                        post("$label: $detail…", true)
                    }
                }
            }
            Thread.sleep(1500L)
        }
        post("$label still installing inside W10M (job $jobId).", false)
    }

    private fun fetchText(url: String): String {
        val conn = openConn(url)
        return try {
            val code = conn.responseCode
            if (code !in 200..299) throw IOException("HTTP $code from $url")
            conn.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
        } finally {
            conn.disconnect()
        }
    }

    private fun downloadFile(url: String, target: File, onPct: (Int) -> Unit) {
        val tmp = File(target.parentFile, "${target.name}.part")
        val conn = openConn(url)
        try {
            val code = conn.responseCode
            if (code !in 200..299) throw IOException("HTTP $code downloading ${target.name}")
            val total = conn.contentLengthLong
            var done = 0L
            var lastPct = -1
            conn.inputStream.use { input ->
                tmp.outputStream().use { output ->
                    val buf = ByteArray(64 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        output.write(buf, 0, n)
                        done += n
                        if (total > 0) {
                            val pct = ((done * 100) / total).toInt().coerceIn(0, 100)
                            if (pct != lastPct && (pct == 100 || pct - lastPct >= 3)) {
                                lastPct = pct
                                onPct(pct)
                            }
                        }
                    }
                }
            }
            if (target.exists()) target.delete()
            if (!tmp.renameTo(target)) {
                tmp.copyTo(target, overwrite = true)
                tmp.delete()
            }
        } catch (e: Exception) {
            tmp.delete()
            throw e
        } finally {
            conn.disconnect()
        }
    }

    private fun openConn(url: String): HttpURLConnection =
        (URL(url).openConnection() as HttpURLConnection).apply {
            instanceFollowRedirects = true
            connectTimeout = 15_000
            readTimeout = 60_000
            setRequestProperty("User-Agent", USER_AGENT)
        }
}
