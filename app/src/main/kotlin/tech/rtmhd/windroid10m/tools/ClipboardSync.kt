package tech.rtmhd.windroid10m.tools

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import run.w10m.app.Session

/** Deduplicated two-way Android <-> Windows 10 Mobile clipboard sync. */
object ClipboardSync {
    @Volatile private var lastSynced: String = ""

    fun onFromWindows(context: Context, text: String) {
        if (text.isEmpty() || text == lastSynced) return
        lastSynced = text
        val cm = context.getSystemService(ClipboardManager::class.java) ?: return
        runCatching {
            cm.setPrimaryClip(ClipData.newPlainText("WinDroid10M", text))
        }
    }

    fun pushAndroidToWindows(context: Context, session: Session, force: Boolean = false): Boolean {
        val cm = context.getSystemService(ClipboardManager::class.java) ?: return false
        val clip = cm.primaryClip ?: return false
        if (clip.itemCount <= 0) return false
        val text = clip.getItemAt(0).coerceToText(context)?.toString() ?: return false
        if (text.isBlank()) return false
        if (!force && text == lastSynced) return false
        lastSynced = text
        session.pushClipboardToWindows(text)
        return true
    }
}
