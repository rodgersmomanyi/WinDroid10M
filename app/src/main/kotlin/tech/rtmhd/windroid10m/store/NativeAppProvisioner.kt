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
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Locale
import java.util.concurrent.Executors
import java.util.zip.Inflater
import java.util.zip.InflaterInputStream

/**
 * On-device 1-tap downloader & sideload provisioner for featured native W10M apps:
 *  - Gecko 155 (`Computershik73/gecko-w10m` GitHub Release)
 *  - Venetium Chromium 150 (`Computershik73/venetium-w10m` GitHub Release)
 *  - Live Store (`https://store.live.net.co/app/580`, fresh signed CDN URL)
 *
 * Downloads directly on-device into `C:\Data\Users\Public\Downloads` and dispatches
 * through [AppInstaller.prepareAndQueue]; never bundles third-party binaries in the APK.
 */
object NativeAppProvisioner {
    private const val GECKO_API = "https://api.github.com/repos/Computershik73/gecko-w10m/releases/latest"
    private const val VENETIUM_API = "https://api.github.com/repos/Computershik73/venetium-w10m/releases/latest"
    private const val LIVESTORE_PAGE = "https://store.live.net.co/app/580"
    private const val NET_NATIVE_FW17_NUPKG =
        "https://api.nuget.org/v3-flatcontainer/microsoft.net.native.sharedlibrary-arm/1.7.3/microsoft.net.native.sharedlibrary-arm.1.7.3.nupkg"
    private const val NET_NATIVE_FW17_ENTRY =
        "tools/SharedLibrary/ret/Native/Microsoft.NET.Native.Framework.1.7.appx"
    private const val NET_NATIVE_FW17_FILE = "Microsoft.NET.Native.Framework.1.7.27413.0_arm.appx"
    private const val NET_NATIVE_RT17_NUPKG =
        "https://api.nuget.org/v3-flatcontainer/microsoft.net.native.compiler/1.7.6/microsoft.net.native.compiler.1.7.6.nupkg"
    private const val NET_NATIVE_RT17_ENTRY =
        "tools/Runtime/arm/Microsoft.NET.Native.Runtime.1.7.appx"
    private const val NET_NATIVE_RT17_FILE = "Microsoft.NET.Native.Runtime.1.7.25531.0_arm.appx"
    private const val USER_AGENT = "WinDroid10M/0.8"

    private val pool = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())

    fun installGecko155(context: Context, onStatus: (text: String, busy: Boolean) -> Unit) =
        installGithubAppx(context, GECKO_API, "Gecko", "gecko", onStatus)

    fun installVenetium(context: Context, onStatus: (text: String, busy: Boolean) -> Unit) =
        installGithubAppx(context, VENETIUM_API, "Venetium", "venetium", onStatus)

    private fun installGithubAppx(
        context: Context,
        apiUrl: String,
        label: String,
        nameHint: String,
        onStatus: (text: String, busy: Boolean) -> Unit,
    ) {
        val appCtx = context.applicationContext
        val post: (String, Boolean) -> Unit = { msg, busy -> main.post { onStatus(msg, busy) } }
        pool.execute {
            try {
                val dlDir = requireDownloadsDir(appCtx)
                post("Checking latest $label release…", true)
                val releaseJson = JSONObject(fetchText(apiUrl))
                val tag = releaseJson.optString("tag_name", "latest")
                val assets = releaseJson.optJSONArray("assets")
                    ?: throw IOException("No release assets found for $label ($tag)")

                var certUrl: String? = null
                var certName = "$label.cer"
                var certSize = 0L
                var appxUrl: String? = null
                var appxName = "${label}_ARM.appx"
                var appxSize = 0L

                for (i in 0 until assets.length()) {
                    val a = assets.getJSONObject(i)
                    val name = a.optString("name")
                    val lower = name.lowercase(Locale.US)
                    val url = a.optString("browser_download_url")
                    val size = a.optLong("size", 0L)
                    if (lower.endsWith(".cer")) {
                        certUrl = url; certName = name; certSize = size
                    } else if (lower.endsWith("_arm.appx") || (lower.endsWith(".appx") && lower.contains(nameHint))) {
                        appxUrl = url; appxName = name; appxSize = size
                    }
                }
                if (appxUrl.isNullOrBlank()) throw IOException("No ARM .appx found in $label $tag")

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

                post("Queuing $label $tag for W10M install…", true)
                val jobId = AppInstaller.prepareAndQueue(
                    context = appCtx,
                    sourceFile = appxFile,
                    mode = AppInstaller.Mode.AUTO,
                    extraCert = certFile,
                )
                pollJob(appCtx, jobId, "$label $tag", isLiveStore = false, post)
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

                // Ensure official Microsoft-signed .NET Native 1.7 ARM framework deps exist in Downloads.
                val fw17 = File(dlDir, NET_NATIVE_FW17_FILE)
                if (!fw17.isFile || fw17.length() < 100_000L) {
                    post("Fetching .NET Native Framework 1.7 ARM…", true)
                    downloadZipEntryViaRange(NET_NATIVE_FW17_NUPKG, NET_NATIVE_FW17_ENTRY, fw17) { pct ->
                        post("Fetching .NET Native Framework 1.7 ARM… $pct%", true)
                    }
                }
                val rt17 = File(dlDir, NET_NATIVE_RT17_FILE)
                if (!rt17.isFile || rt17.length() < 50_000L) {
                    post("Fetching .NET Native Runtime 1.7 ARM…", true)
                    downloadZipEntryViaRange(NET_NATIVE_RT17_NUPKG, NET_NATIVE_RT17_ENTRY, rt17) { pct ->
                        post("Fetching .NET Native Runtime 1.7 ARM… $pct%", true)
                    }
                }

                post("Fetching fresh Live Store link…", true)
                val html = fetchText(LIVESTORE_PAGE)
                val match = Regex("""https://[^"\s'<>]+\.appxbundle[^"\s'<>]*""", RegexOption.IGNORE_CASE)
                    .find(html)
                    ?: throw IOException("Could not find .appxbundle download URL on store.live.net.co")
                val bundleUrl = match.value.replace("&amp;", "&")
                val target = File(dlDir, "LiveStore-Ammonium.appxbundle")

                post("Downloading Live Store bundle…", true)
                downloadFile(bundleUrl, target) { pct -> post("Downloading Live Store… $pct%", true) }

                post("Queuing Live Store + .NET Native 1.7 ARM…", true)
                val jobId = AppInstaller.prepareAndQueue(
                    context = appCtx,
                    sourceFile = target,
                    mode = AppInstaller.Mode.LOOSE_DEV,
                    extraDeps = listOf(fw17, rt17),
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
        val deadline = System.currentTimeMillis() + 180_000L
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

    private fun fetchRange(url: String, start: Long, end: Long): ByteArray {
        val conn = openConn(url).apply {
            setRequestProperty("Range", "bytes=$start-$end")
        }
        return try {
            val code = conn.responseCode
            if (code != 206 && code != 200) throw IOException("HTTP $code reading range $start-$end from $url")
            conn.inputStream.use { it.readBytes() }
        } finally {
            conn.disconnect()
        }
    }

    /**
     * Extracts a single file from a remote ZIP/NuGet archive using HTTP Range requests,
     * so we pull ~3 MB of official Microsoft-signed ARM .appx packages instead of ~150 MB of .nupkg files.
     */
    private fun downloadZipEntryViaRange(url: String, entryPath: String, target: File, onPct: (Int) -> Unit) {
        val head = openConn(url).apply { requestMethod = "HEAD" }
        val total = try {
            val code = head.responseCode
            if (code !in 200..299) throw IOException("HTTP $code checking $url")
            head.contentLengthLong
        } finally {
            head.disconnect()
        }
        if (total <= 22L) throw IOException("Invalid remote archive size ($total) for $url")

        val tailStart = (total - 65_536L).coerceAtLeast(0L)
        val tail = fetchRange(url, tailStart, total - 1L)
        var eocd = -1
        for (i in tail.size - 22 downTo 0) {
            if (tail[i] == 0x50.toByte() && tail[i + 1] == 0x4b.toByte() &&
                tail[i + 2] == 0x05.toByte() && tail[i + 3] == 0x06.toByte()
            ) {
                eocd = i
                break
            }
        }
        if (eocd < 0) throw IOException("ZIP EOCD not found in $url")
        val tailBuf = ByteBuffer.wrap(tail).order(ByteOrder.LITTLE_ENDIAN)
        val cdSize = tailBuf.getInt(eocd + 12).toLong() and 0xFFFFFFFFL
        val cdOffset = tailBuf.getInt(eocd + 16).toLong() and 0xFFFFFFFFL

        val cd = fetchRange(url, cdOffset, cdOffset + cdSize - 1L)
        val cdBuf = ByteBuffer.wrap(cd).order(ByteOrder.LITTLE_ENDIAN)
        var pos = 0
        var compMethod = -1
        var compSize = 0L
        var lhOffset = 0L
        val wanted = entryPath.replace('\\', '/')
        while (pos + 46 <= cd.size) {
            if (cd[pos] != 0x50.toByte() || cd[pos + 1] != 0x4b.toByte() ||
                cd[pos + 2] != 0x01.toByte() || cd[pos + 3] != 0x02.toByte()
            ) break
            val method = cdBuf.getShort(pos + 10).toInt() and 0xFFFF
            val cSize = cdBuf.getInt(pos + 20).toLong() and 0xFFFFFFFFL
            val nameLen = cdBuf.getShort(pos + 28).toInt() and 0xFFFF
            val extraLen = cdBuf.getShort(pos + 30).toInt() and 0xFFFF
            val commentLen = cdBuf.getShort(pos + 32).toInt() and 0xFFFF
            val localOff = cdBuf.getInt(pos + 42).toLong() and 0xFFFFFFFFL
            val name = String(cd, pos + 46, nameLen, Charsets.UTF_8).replace('\\', '/')
            if (name.equals(wanted, ignoreCase = true)) {
                compMethod = method
                compSize = cSize
                lhOffset = localOff
                break
            }
            pos += 46 + nameLen + extraLen + commentLen
        }
        if (compMethod < 0) throw IOException("Entry not found in remote archive: $entryPath")
        if (compMethod != 0 && compMethod != 8) throw IOException("Unsupported ZIP compression method: $compMethod")

        val lh = fetchRange(url, lhOffset, lhOffset + 29L)
        val lhBuf = ByteBuffer.wrap(lh).order(ByteOrder.LITTLE_ENDIAN)
        val lhNameLen = lhBuf.getShort(26).toInt() and 0xFFFF
        val lhExtraLen = lhBuf.getShort(28).toInt() and 0xFFFF
        val dataStart = lhOffset + 30L + lhNameLen + lhExtraLen

        val tmp = File(target.parentFile, "${target.name}.part")
        val conn = openConn(url).apply {
            setRequestProperty("Range", "bytes=$dataStart-${dataStart + compSize - 1L}")
        }
        try {
            val code = conn.responseCode
            if (code != 206 && code != 200) throw IOException("HTTP $code downloading $entryPath")
            val rawIn = conn.inputStream
            val src = if (compMethod == 8) InflaterInputStream(rawIn, Inflater(true)) else rawIn
            var done = 0L
            var lastPct = -1
            src.use { input ->
                tmp.outputStream().use { output ->
                    val buf = ByteArray(64 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        output.write(buf, 0, n)
                        done += n
                        if (compSize > 0) {
                            val pct = ((done * 100) / compSize).toInt().coerceIn(0, 100)
                            if (pct != lastPct && (pct == 100 || pct - lastPct >= 5)) {
                                lastPct = pct
                                onPct(pct)
                            }
                        }
                    }
                }
            }
            if (tmp.length() <= 0L) throw IOException("Extracted empty file for $entryPath")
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
