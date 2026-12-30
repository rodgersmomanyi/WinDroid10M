package tech.rtmhd.windroid10m.web

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.net.URLEncoder

data class WebEntry(val title: String, val url: String, val timestamp: Long)

enum class SearchEngine(val label: String, val homeUrl: String, val queryPrefix: String) {
    GOOGLE("Google", "https://www.google.com/", "https://www.google.com/search?q="),
    DUCKDUCKGO("DuckDuckGo", "https://duckduckgo.com/", "https://duckduckgo.com/?q="),
    BING("Bing", "https://www.bing.com/", "https://www.bing.com/search?q="),
    BRAVE("Brave", "https://search.brave.com/", "https://search.brave.com/search?q="),
}

object BrowserStore {
    private const val PREFS = "w10m_browser"
    private const val KEY_BOOKMARKS = "bookmarks"
    private const val KEY_HISTORY = "history"
    private const val KEY_DOWNLOADS = "downloads"
    private const val KEY_ENGINE = "search_engine"
    private const val KEY_ADBLOCK = "adblock"
    private const val KEY_DARK = "force_dark"
    private const val KEY_DATA_SAVER = "data_saver"
    private const val KEY_BG_AUDIO = "bg_audio"
    private const val KEY_COHERENCE = "coherence_mode"
    private const val MAX_HISTORY = 300
    private const val MAX_DOWNLOADS = 100

    private fun prefs(context: Context) = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun adBlockEnabled(context: Context): Boolean = prefs(context).getBoolean(KEY_ADBLOCK, true)
    fun setAdBlockEnabled(context: Context, on: Boolean) = prefs(context).edit().putBoolean(KEY_ADBLOCK, on).apply()

    fun forceDarkMode(context: Context): Boolean = prefs(context).getBoolean(KEY_DARK, false)
    fun setForceDarkMode(context: Context, on: Boolean) = prefs(context).edit().putBoolean(KEY_DARK, on).apply()

    fun dataSaver(context: Context): Boolean = prefs(context).getBoolean(KEY_DATA_SAVER, false)
    fun setDataSaver(context: Context, on: Boolean) = prefs(context).edit().putBoolean(KEY_DATA_SAVER, on).apply()

    fun backgroundAudio(context: Context): Boolean = prefs(context).getBoolean(KEY_BG_AUDIO, true)
    fun setBackgroundAudio(context: Context, on: Boolean) = prefs(context).edit().putBoolean(KEY_BG_AUDIO, on).apply()

    fun coherenceMode(context: Context): Boolean = prefs(context).getBoolean(KEY_COHERENCE, true)
    fun setCoherenceMode(context: Context, on: Boolean) = prefs(context).edit().putBoolean(KEY_COHERENCE, on).apply()

    fun searchEngine(context: Context): SearchEngine {
        val name = prefs(context).getString(KEY_ENGINE, SearchEngine.GOOGLE.name)
        return SearchEngine.entries.firstOrNull { it.name == name } ?: SearchEngine.GOOGLE
    }

    fun setSearchEngine(context: Context, engine: SearchEngine) {
        prefs(context).edit().putString(KEY_ENGINE, engine.name).apply()
    }

    fun resolveInput(context: Context, raw: String): String {
        val s = raw.trim()
        if (s.isEmpty()) return searchEngine(context).homeUrl
        if (s.startsWith("http://", true) || s.startsWith("https://", true) || s == "about:blank") return s
        val looksLikeHost = !s.contains(' ') && (s.contains('.') || s.startsWith("localhost", true))
        return if (looksLikeHost) {
            if (s.startsWith("localhost", true) || s.startsWith("127.0.0.1")) "http://$s" else "https://$s"
        } else {
            searchEngine(context).queryPrefix + URLEncoder.encode(s, "UTF-8")
        }
    }

    fun bookmarks(context: Context): List<WebEntry> = loadList(context, KEY_BOOKMARKS)

    fun toggleBookmark(context: Context, title: String, url: String): Boolean {
        if (url.isBlank() || url == "about:blank") return false
        val list = bookmarks(context).toMutableList()
        val idx = list.indexOfFirst { it.url == url }
        return if (idx >= 0) {
            list.removeAt(idx)
            saveList(context, KEY_BOOKMARKS, list)
            false
        } else {
            list.add(0, WebEntry(title.ifBlank { url }, url, System.currentTimeMillis()))
            saveList(context, KEY_BOOKMARKS, list)
            true
        }
    }

    fun isBookmarked(context: Context, url: String): Boolean = bookmarks(context).any { it.url == url }

    fun history(context: Context): List<WebEntry> = loadList(context, KEY_HISTORY)

    fun recordHistory(context: Context, title: String, url: String) {
        if (!url.startsWith("http://") && !url.startsWith("https://")) return
        val list = history(context).filterNot { it.url == url }.toMutableList()
        list.add(0, WebEntry(title.ifBlank { url }, url, System.currentTimeMillis()))
        if (list.size > MAX_HISTORY) list.subList(MAX_HISTORY, list.size).clear()
        saveList(context, KEY_HISTORY, list)
    }

    fun clearHistory(context: Context) = saveList(context, KEY_HISTORY, emptyList())

    fun downloads(context: Context): List<WebEntry> = loadList(context, KEY_DOWNLOADS)

    fun recordDownload(context: Context, fileName: String, path: String) {
        val list = downloads(context).toMutableList()
        list.add(0, WebEntry(fileName, path, System.currentTimeMillis()))
        if (list.size > MAX_DOWNLOADS) list.subList(MAX_DOWNLOADS, list.size).clear()
        saveList(context, KEY_DOWNLOADS, list)
    }

    private fun loadList(context: Context, key: String): List<WebEntry> {
        val raw = prefs(context).getString(key, null) ?: return emptyList()
        val out = mutableListOf<WebEntry>()
        runCatching {
            val arr = JSONArray(raw)
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                out += WebEntry(o.optString("t"), o.optString("u"), o.optLong("ts"))
            }
        }
        return out
    }

    private fun saveList(context: Context, key: String, items: List<WebEntry>) {
        val arr = JSONArray()
        for (e in items) {
            arr.put(JSONObject().apply {
                put("t", e.title)
                put("u", e.url)
                put("ts", e.timestamp)
            })
        }
        prefs(context).edit().putString(key, arr.toString()).apply()
    }
}
