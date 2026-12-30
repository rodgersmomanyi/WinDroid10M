package tech.rtmhd.windroid10m.web

import android.net.Uri
import android.webkit.WebResourceResponse
import java.io.ByteArrayInputStream
import java.util.Locale

/** Fast in-memory ad and tracker domain blocker for Chromium WebViews. */
object AdBlocker {
    private val blockedHosts: HashSet<String> = hashSetOf(
        "doubleclick.net",
        "googlesyndication.com",
        "googleadservices.com",
        "google-analytics.com",
        "googletagmanager.com",
        "googletagservices.com",
        "adservice.google.com",
        "pagead2.googlesyndication.com",
        "tpc.googlesyndication.com",
        "taboola.com",
        "outbrain.com",
        "scorecardresearch.com",
        "criteo.com",
        "criteo.net",
        "adroll.com",
        "amazon-adsystem.com",
        "advertising.com",
        "adsrvr.org",
        "adnxs.com",
        "rubiconproject.com",
        "pubmatic.com",
        "openx.net",
        "moatads.com",
        "casalemedia.com",
        "popads.net",
        "popcash.net",
        "propellerads.com",
        "exoclick.com",
        "quantserve.com",
        "chartbeat.com",
        "hotjar.com",
        "branch.io",
        "adjust.com",
        "appsflyer.com",
        "smartadserver.com",
        "yieldmo.com",
        "sharethrough.com",
        "media.net",
        "zedo.com",
        "bidswitch.net",
        "tapad.com",
        "demdex.net",
        "krxd.net",
        "mgid.com",
        "revcontent.com",
    )

    fun isBlocked(url: Uri?): Boolean {
        val rawHost = url?.host?.lowercase(Locale.US) ?: return false
        var host = rawHost
        while (true) {
            if (host in blockedHosts) return true
            val dot = host.indexOf('.')
            if (dot < 0 || dot >= host.length - 1) return false
            host = host.substring(dot + 1)
        }
    }

    fun emptyResponse(): WebResourceResponse =
        WebResourceResponse("text/plain", "utf-8", ByteArrayInputStream(ByteArray(0)))
}
