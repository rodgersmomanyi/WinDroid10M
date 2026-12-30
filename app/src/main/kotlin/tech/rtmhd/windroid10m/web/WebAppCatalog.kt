package tech.rtmhd.windroid10m.web

import android.content.Context
import android.webkit.WebView
import org.json.JSONArray
import org.json.JSONObject

data class WebAppSpec(
    val id: String,
    val title: String,
    val url: String,
    val accentColor: Int,
    val category: String,
    val glyph: String,
    val desktopUa: Boolean = false,
    val androidPackage: String? = null,
    val pinnedByDefault: Boolean = false,
    val isBrowser: Boolean = false,
    val isCustom: Boolean = false,
)

object WebAppCatalog {
    private const val PREFS = "w10m_webapps"
    private const val KEY_CUSTOM = "custom_apps_json"

    val builtIn: List<WebAppSpec> = listOf(
        WebAppSpec(
            id = "chromium",
            title = "Chromium",
            url = "https://www.google.com/",
            accentColor = 0xFF0078D7.toInt(),
            category = "Browser",
            glyph = "C",
            androidPackage = "com.android.chrome",
            pinnedByDefault = true,
            isBrowser = true,
        ),
        WebAppSpec(
            id = "youtube",
            title = "YouTube",
            url = "https://m.youtube.com/",
            accentColor = 0xFFE62117.toInt(),
            category = "Video",
            glyph = "▶",
            androidPackage = "com.google.android.youtube",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "tiktok",
            title = "TikTok",
            url = "https://www.tiktok.com/",
            accentColor = 0xFF111827.toInt(),
            category = "Video",
            glyph = "♪",
            androidPackage = "com.zhiliaoapp.musically",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "instagram",
            title = "Instagram",
            url = "https://www.instagram.com/",
            accentColor = 0xFFC13584.toInt(),
            category = "Social",
            glyph = "◎",
            androidPackage = "com.instagram.android",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "whatsapp",
            title = "WhatsApp",
            url = "https://web.whatsapp.com/",
            accentColor = 0xFF1DA851.toInt(),
            category = "Chat",
            glyph = "✆",
            desktopUa = true,
            androidPackage = "com.whatsapp",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "x",
            title = "X",
            url = "https://x.com/",
            accentColor = 0xFF1F2937.toInt(),
            category = "Social",
            glyph = "𝕏",
            androidPackage = "com.twitter.android",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "spotify",
            title = "Spotify",
            url = "https://open.spotify.com/",
            accentColor = 0xFF1DB954.toInt(),
            category = "Music",
            glyph = "♫",
            androidPackage = "com.spotify.music",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "telegram",
            title = "Telegram",
            url = "https://web.telegram.org/a/",
            accentColor = 0xFF229ED9.toInt(),
            category = "Chat",
            glyph = "➤",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "reddit",
            title = "Reddit",
            url = "https://www.reddit.com/",
            accentColor = 0xFFFF4500.toInt(),
            category = "Social",
            glyph = "R",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "facebook",
            title = "Facebook",
            url = "https://m.facebook.com/",
            accentColor = 0xFF1877F2.toInt(),
            category = "Social",
            glyph = "f",
            androidPackage = "com.facebook.katana",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "maps",
            title = "Maps+",
            url = "https://www.google.com/maps",
            accentColor = 0xFF0F9D58.toInt(),
            category = "Travel",
            glyph = "⌖",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "livestore",
            title = "Live Store",
            url = "https://store.live.net.co/",
            accentColor = 0xFF6B21A8.toInt(),
            category = "Store",
            glyph = "🛍",
            pinnedByDefault = true,
        ),
        WebAppSpec(
            id = "gmail",
            title = "Gmail",
            url = "https://mail.google.com/mail/mu/",
            accentColor = 0xFFEA4335.toInt(),
            category = "Productivity",
            glyph = "M",
        ),
        WebAppSpec(
            id = "outlook",
            title = "Outlook",
            url = "https://outlook.live.com/mail/",
            accentColor = 0xFF0072C6.toInt(),
            category = "Productivity",
            glyph = "O",
        ),
        WebAppSpec(
            id = "chatgpt",
            title = "ChatGPT",
            url = "https://chatgpt.com/",
            accentColor = 0xFF10A37F.toInt(),
            category = "AI",
            glyph = "✦",
        ),
        WebAppSpec(
            id = "github",
            title = "GitHub",
            url = "https://github.com/",
            accentColor = 0xFF24292F.toInt(),
            category = "Dev",
            glyph = "GH",
        ),
        WebAppSpec(
            id = "discord",
            title = "Discord",
            url = "https://discord.com/app",
            accentColor = 0xFF5865F2.toInt(),
            category = "Chat",
            glyph = "D",
            desktopUa = true,
        ),
        WebAppSpec(
            id = "twitch",
            title = "Twitch",
            url = "https://m.twitch.tv/",
            accentColor = 0xFF9146FF.toInt(),
            category = "Video",
            glyph = "Tv",
        ),
        WebAppSpec(
            id = "soundcloud",
            title = "SoundCloud",
            url = "https://m.soundcloud.com/",
            accentColor = 0xFFFF5500.toInt(),
            category = "Music",
            glyph = "SC",
        ),
        WebAppSpec(
            id = "wikipedia",
            title = "Wikipedia",
            url = "https://en.m.wikipedia.org/",
            accentColor = 0xFF4B5563.toInt(),
            category = "Reference",
            glyph = "W",
        ),
        WebAppSpec(
            id = "notion",
            title = "Notion",
            url = "https://www.notion.so/",
            accentColor = 0xFF2D2D2D.toInt(),
            category = "Productivity",
            glyph = "N",
        ),
        WebAppSpec(
            id = "rtmhd-podcasts",
            title = "RTM-HD Podcasts",
            url = "https://podcasts.rtmhd.tech/",
            accentColor = 0xFF0050EF.toInt(),
            category = "Music",
            glyph = "P",
        ),
    )

    fun customApps(context: Context): List<WebAppSpec> {
        val raw = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(KEY_CUSTOM, null) ?: return emptyList()
        val out = mutableListOf<WebAppSpec>()
        runCatching {
            val arr = JSONArray(raw)
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                val id = o.optString("id")
                val title = o.optString("title")
                val url = o.optString("url")
                if (id.isBlank() || title.isBlank() || url.isBlank()) continue
                out += WebAppSpec(
                    id = id,
                    title = title,
                    url = url,
                    accentColor = o.optInt("accentColor", 0xFF0078D7.toInt()),
                    category = o.optString("category", "Custom"),
                    glyph = o.optString("glyph", title.take(1).uppercase()),
                    desktopUa = o.optBoolean("desktopUa", false),
                    pinnedByDefault = true,
                    isCustom = true,
                )
            }
        }
        return out
    }

    fun saveCustomApp(context: Context, spec: WebAppSpec) {
        val list = customApps(context).filterNot { it.id == spec.id }.toMutableList()
        list.add(0, spec.copy(isCustom = true, pinnedByDefault = true))
        persistCustomApps(context, list)
    }

    fun removeCustomApp(context: Context, id: String) {
        val list = customApps(context).filterNot { it.id == id }
        persistCustomApps(context, list)
    }

    private fun persistCustomApps(context: Context, list: List<WebAppSpec>) {
        val arr = JSONArray()
        for (a in list) {
            arr.put(
                JSONObject().apply {
                    put("id", a.id)
                    put("title", a.title)
                    put("url", a.url)
                    put("accentColor", a.accentColor)
                    put("category", a.category)
                    put("glyph", a.glyph)
                    put("desktopUa", a.desktopUa)
                },
            )
        }
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(KEY_CUSTOM, arr.toString()).apply()
    }

    fun all(context: Context): List<WebAppSpec> = builtIn + customApps(context)

    fun pinned(context: Context): List<WebAppSpec> =
        builtIn.filter { it.pinnedByDefault } + customApps(context)

    fun find(context: Context, id: String): WebAppSpec? =
        all(context).firstOrNull { it.id.equals(id, ignoreCase = true) }

    fun slugify(input: String): String {
        val cleaned = input.lowercase().replace(Regex("[^a-z0-9]+"), "-").trim('-')
        return cleaned.take(32).ifEmpty { "site" }
    }

    fun detectChromiumVersion(context: Context): String {
        val ver = runCatching { WebView.getCurrentWebViewPackage()?.versionName }.getOrNull()
        return ver?.takeIf { it.isNotBlank() } ?: "134.0.0.0"
    }

    fun chromiumMajor(context: Context): String = detectChromiumVersion(context).substringBefore('.').ifBlank { "134" }

    fun mobileUserAgent(context: Context): String {
        val major = chromiumMajor(context)
        return "Mozilla/5.0 (Linux; Android 15; Pixel 7 Pro) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/$major.0.0.0 Mobile Safari/537.36"
    }

    fun desktopUserAgent(context: Context): String {
        val major = chromiumMajor(context)
        return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/$major.0.0.0 Safari/537.36"
    }
}
