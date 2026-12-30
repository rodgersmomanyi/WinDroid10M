package tech.rtmhd.windroid10m.web

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import run.w10m.app.AppInstaller
import run.w10m.app.Session
import run.w10m.app.Windows
import run.w10m.app.WindowsFiles
import java.io.File
import java.io.FileOutputStream
import java.util.UUID

/**
 * Generates a loose Windows 10 Mobile ARM64 UWP bridge package from `webapp_template.exe`
 * and queues it via WinDroid's Developer Mode installer so ANY website becomes a real
 * W10M Start Screen Live Tile.
 */
object WebAppTilePinner {
    sealed interface PinResult {
        data class Queued(val packageName: String, val jobId: String, val windowsRunning: Boolean) : PinResult
        data class SavedOnly(val reason: String) : PinResult
    }

    fun pin(context: Context, spec: WebAppSpec): PinResult {
        WebAppCatalog.saveCustomApp(context, spec)
        val windows = Windows(context)
        val drive = windows.drive
        if (!windows.isImageInstalled() || !drive.isDirectory) {
            return PinResult.SavedOnly("Saved to Quick Dock. Unpack Windows 10 Mobile to pin Start-screen tiles.")
        }

        val slug = WebAppCatalog.slugify(spec.id).replace('-', '_').take(24).ifEmpty { "site" }
        val pkgName = "W10M.Web.$slug"
        val pkgDir = File(AppInstaller.appsDir(context), pkgName)
        val assetsDir = File(pkgDir, "Assets")
        if (!assetsDir.mkdirs() && !assetsDir.isDirectory) {
            return PinResult.SavedOnly("Saved to Quick Dock (could not create staging folder).")
        }

        val exeTarget = File(pkgDir, "webapp.exe")
        val templateFile = File(drive, "Programs/W10M/webapp_template.exe")
        val copied = if (templateFile.isFile) {
            runCatching { templateFile.copyTo(exeTarget, overwrite = true) }.isSuccess
        } else {
            runCatching {
                context.assets.open("overlay/Programs/W10M/webapp_template.exe").use { input ->
                    exeTarget.outputStream().use { output -> input.copyTo(output) }
                }
            }.isSuccess
        }
        if (!copied || !exeTarget.isFile) {
            return PinResult.SavedOnly("Saved to Quick Dock (webapp_template.exe missing in image).")
        }

        val cfg = buildString {
            append("id=").append(spec.id.replace("\n", "")).append('\n')
            append("verb=webapp\n")
            append("url=").append(spec.url.replace("\n", "")).append('\n')
            append("title=").append(spec.title.replace("\n", "")).append('\n')
            append("subtitle=WinDroid10M Chromium WebApp\n")
        }
        File(pkgDir, "app.cfg").writeText(cfg, Charsets.UTF_8)

        val productGuid = UUID.nameUUIDFromBytes(pkgName.toByteArray(Charsets.UTF_8)).toString()
        val esc = { s: String ->
            s.replace("&", "&amp;")
                .replace("<", "&lt;")
                .replace(">", "&gt;")
                .replace("\"", "&quot;")
                .replace("'", "&apos;")
        }
        val manifest = """
            <?xml version="1.0" encoding="utf-8"?>
            <Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10" xmlns:mp="http://schemas.microsoft.com/appx/2014/phone/manifest" xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10" IgnorableNamespaces="uap mp">
              <Identity Name="$pkgName" Publisher="CN=W10M" Version="1.0.0.0" ProcessorArchitecture="arm64" />
              <mp:PhoneIdentity PhoneProductId="$productGuid" PhonePublisherId="00000000-0000-0000-0000-000000000000" />
              <Properties><DisplayName>${esc(spec.title)}</DisplayName><PublisherDisplayName>WinDroid10M</PublisherDisplayName><Logo>Assets\Store.png</Logo></Properties>
              <Dependencies><TargetDeviceFamily Name="Windows.Universal" MinVersion="10.0.14393.0" MaxVersionTested="10.0.15254.0" /></Dependencies>
              <Resources><Resource Language="en-US" /></Resources>
              <Applications>
                <Application Id="App" Executable="webapp.exe" EntryPoint="$pkgName.App">
                  <uap:VisualElements DisplayName="${esc(spec.title)}" Description="${esc(spec.url)}" BackgroundColor="#${"%06X".format(spec.accentColor and 0xFFFFFF)}" Square150x150Logo="Assets\Tile.png" Square44x44Logo="Assets\Small.png">
                    <uap:DefaultTile Square71x71Logo="Assets\Tile71.png" ShortName="${esc(spec.title)}"><uap:ShowNameOnTiles><uap:ShowOn Tile="square150x150Logo" /></uap:ShowNameOnTiles></uap:DefaultTile>
                    <uap:SplashScreen Image="Assets\Splash.png" />
                  </uap:VisualElements>
                </Application>
              </Applications>
              <Capabilities><Capability Name="internetClient" /></Capabilities>
            </Package>
        """.trimIndent()
        File(pkgDir, "AppxManifest.xml").writeText(manifest, Charsets.UTF_8)

        writeTilePng(File(assetsDir, "Small.png"), 176, 176, spec.glyph, spec.accentColor)
        writeTilePng(File(assetsDir, "Tile71.png"), 284, 284, spec.glyph, spec.accentColor)
        writeTilePng(File(assetsDir, "Tile.png"), 450, 450, spec.glyph, spec.accentColor)
        writeTilePng(File(assetsDir, "Store.png"), 200, 200, spec.glyph, spec.accentColor)
        writeTilePng(File(assetsDir, "Splash.png"), 1240, 600, spec.glyph, spec.accentColor)

        val jobId = "web_${System.currentTimeMillis()}"
        val winDir = WindowsFiles.toWindowsPath(drive, pkgDir)
        val winManifest = WindowsFiles.toWindowsPath(drive, File(pkgDir, "AppxManifest.xml"))
        val body = buildString {
            append("id=").append(jobId).append('\n')
            append("mode=loose\n")
            append("file=").append(winManifest).append('\n')
            append("loose=").append(winDir).append('\n')
            append("pkg_name=").append(pkgName).append('\n')
            append("pkg_publisher=CN=W10M\n")
        }
        val tmp = File(AppInstaller.queueDir(context), "$jobId.job.new")
        val dst = File(AppInstaller.queueDir(context), "$jobId.job")
        tmp.writeText(body, Charsets.UTF_8)
        tmp.renameTo(dst)

        val statusTmp = File(AppInstaller.statusDir(context), "$jobId.txt.new")
        val statusDst = File(AppInstaller.statusDir(context), "$jobId.txt")
        statusTmp.writeText("state=queued\nstep=queued\nhr=0x00000000\nmethod=loose\nmessage=Queued tile ${spec.title}\n", Charsets.UTF_8)
        statusTmp.renameTo(statusDst)

        val triggered = Session.get(context).triggerInstallQueue()
        return PinResult.Queued(pkgName, jobId, triggered)
    }

    private fun writeTilePng(file: File, width: Int, height: Int, glyph: String, accent: Int) {
        val bmp = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bmp)
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        canvas.drawColor(Color.TRANSPARENT)

        val minDim = minOf(width, height).toFloat()
        val circleSize = minDim * 0.62f
        val left = (width - circleSize) / 2f
        val top = (height - circleSize) / 2f
        paint.color = accent or (0xFF shl 24)
        canvas.drawRoundRect(RectF(left, top, left + circleSize, top + circleSize), circleSize * 0.16f, circleSize * 0.16f, paint)

        paint.color = Color.WHITE
        paint.textAlign = Paint.Align.CENTER
        paint.typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        paint.textSize = circleSize * 0.52f
        val fm = paint.fontMetrics
        val baseline = height / 2f - (fm.ascent + fm.descent) / 2f
        canvas.drawText(glyph.take(2), width / 2f, baseline, paint)

        FileOutputStream(file).use { out ->
            bmp.compress(Bitmap.CompressFormat.PNG, 100, out)
        }
        bmp.recycle()
    }
}
