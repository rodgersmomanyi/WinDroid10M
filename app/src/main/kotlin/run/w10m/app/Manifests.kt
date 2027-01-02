package run.w10m.app

import android.util.Xml
import org.xmlpull.v1.XmlPullParser
import java.io.InputStream
import java.io.StringReader
import java.nio.ByteBuffer
import java.nio.charset.Charset
import java.nio.charset.CodingErrorAction

/**
 * The text of a package's manifest, whatever it is encoded in.
 *
 * Visual Studio writes them as UTF-8 with a byte order mark, older tools for Windows Phone as UTF-16. Windows reads both. Android's
 * parser does, too, but only from bytes: a mark that is still in front of a text is an "Unexpected token" to it. From bytes, in turn,
 * it believes a declaration "utf-16" in a file that is not, and refuses blank lines at the top, which packages made by hand have.
 */
object Manifests {
    private val DECLARED = Regex("""^\s*<\?xml[^>]*?\sencoding\s*=\s*["']([A-Za-z0-9._-]+)["']""")

    fun read(stream: InputStream): String = decode(stream.use { it.readBytes() })

    fun decode(bytes: ByteArray): String {
        fun at(i: Int) = if (i < bytes.size) bytes[i].toInt() and 0xFF else -1
        val text = when {
            at(0) == 0xEF && at(1) == 0xBB && at(2) == 0xBF -> String(bytes, Charsets.UTF_8)
            at(0) == 0xFF && at(1) == 0xFE -> String(bytes, Charsets.UTF_16LE)
            at(0) == 0xFE && at(1) == 0xFF -> String(bytes, Charsets.UTF_16BE)
            // Without a mark: a manifest begins with "<" or a blank, so the other half of its first letter is 0.
            bytes.size >= 2 && at(0) != 0 && at(1) == 0 -> String(bytes, Charsets.UTF_16LE)
            bytes.size >= 2 && at(0) == 0 && at(1) != 0 -> String(bytes, Charsets.UTF_16BE)
            else -> utf8(bytes) ?: String(bytes, declared(bytes))
        }
        return text.trimStart { it == '\uFEFF' || it.isWhitespace() }.trimEnd('\u0000')
    }

    /** Null if it is none. What is valid UTF-8 is hardly ever anything else, whatever it says of itself. */
    private fun utf8(bytes: ByteArray): String? = runCatching {
        Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT)
            .decode(ByteBuffer.wrap(bytes)).toString()
    }.getOrNull()

    private fun declared(bytes: ByteArray): Charset {
        val name = DECLARED.find(String(bytes, 0, minOf(bytes.size, 256), Charsets.ISO_8859_1))?.groupValues?.get(1)
        val said = name?.let { runCatching { Charset.forName(it) }.getOrNull() }
        return if (said == null || said.name().startsWith("UTF-16") || said == Charsets.UTF_8) Charsets.ISO_8859_1 else said
    }

    /** As bytes for a file, in UTF-8; its declaration says so, too. */
    fun encode(text: String): ByteArray {
        val m = DECLARED.find(text)?.groups?.get(1)
        return (if (m == null || m.value.equals("utf-8", ignoreCase = true)) text else text.replaceRange(m.range, "utf-8")).toByteArray(Charsets.UTF_8)
    }

    fun parser(text: String): XmlPullParser = Xml.newPullParser().apply { setInput(StringReader(text)) }
}
