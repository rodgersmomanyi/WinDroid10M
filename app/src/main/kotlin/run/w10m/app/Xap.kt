package run.w10m.app

import android.content.Context
import android.graphics.Bitmap
import org.xmlpull.v1.XmlPullParser
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Locale

/**
 * Apps of Windows Phone 7 and 8 (`.xap`), made into packages that Windows 10 Mobile registers in developer mode.
 *
 * Windows has an installer of its own for them. It asks for the Store's licence, which these files do not have, and WinDroid leaves that
 * alone. But the app model of Windows 10 runs the same programs, if a manifest of its own kind says what there is to run. So the
 * folder gets an AppxManifest.xml with what the WMAppManifest.xml says (docs/research/11-apps.md, section 8):
 *  - An app with a program of its own ("Modern Native") is an ordinary package then. Its WMAppManifest.xml has to go: with it Windows
 *    takes the app for a Silverlight one. It gets our AgHostSvcs.dll (kernel/driver/phone8), by which it learns its product id.
 *  - A Silverlight app is run by Windows' AGHost.exe, which reads the WMAppManifest.xml, and only one of the version 8.1.
 *  - So is a game made with XNA. By our AgHostSvcs.dll the host learns that it is one.
 */
object Xap {
    const val MANIFEST = "WMAppManifest.xml"
    private const val LICENCE_HEADER = "WMAppPRHeader.xml"
    private const val NO_ID = "00000000-0000-0000-0000-000000000000"
    private const val HOST_LIBRARY = "AgHostSvcs.dll"
    private const val HOST_LIBRARY_ASSET = "overlay/Programs/W10M/Phone8/$HOST_LIBRARY"
    private const val PLAIN_PICTURE = "WinDroid.Logo.png"

    class Server(val path: String, val classes: List<Pair<String, String>>)

    class App(
        val productId: String,
        val publisherId: String,
        val title: String,
        val publisher: String,
        val version: String,
        val runtime: String,
        val program: String,
        val page: String,
        val language: String,
        /** By the element that names it, in the order of the file. */
        val pictures: List<Pair<String, String>>,
        val capabilities: List<String>,
        val protocols: List<String>,
        val servers: List<Server>,
        val hasAgent: Boolean,
    ) {
        val isNative: Boolean get() = runtime.equals("Modern Native", ignoreCase = true)
        val isXna: Boolean get() = runtime.equals("XNA", ignoreCase = true)
    }

    class Prepared(val packageName: String, val publisher: String, val app: App)

    fun parse(xml: String): App {
        val p = Manifests.parser(xml)
        var productId = ""
        var publisherId = ""
        var title = ""
        var publisher = ""
        var version = ""
        var runtime = ""
        var program = ""
        var page = ""
        var language = ""
        var hasAgent = false
        val pictures = mutableListOf<Pair<String, String>>()
        val capabilities = mutableListOf<String>()
        val protocols = mutableListOf<String>()
        val servers = mutableListOf<Server>()
        var serverPath: String? = null
        var classes = mutableListOf<Pair<String, String>>()
        fun of(name: String) = p.getAttributeValue(null, name)?.trim().orEmpty()

        while (p.eventType != XmlPullParser.END_DOCUMENT) {
            if (p.eventType == XmlPullParser.START_TAG) {
                when (p.name) {
                    "App" -> {
                        productId = id(of("ProductID"))
                        publisherId = id(of("PublisherID"))
                        title = of("Title")
                        publisher = of("Publisher").ifBlank { of("Author") }
                        version = of("Version")
                        runtime = of("RuntimeType")
                    }
                    "DefaultLanguage" -> language = of("code")
                    "DefaultTask" -> {
                        program = of("ImagePath")
                        page = of("NavigationPage")
                    }
                    "BackgroundServiceAgent" -> hasAgent = true
                    "Capability" -> of("Name").takeIf { it.isNotEmpty() }?.let { capabilities += it }
                    "Protocol" -> of("Name").takeIf { it.isNotEmpty() }?.let { protocols += it }
                    "InProcessServer" -> {
                        serverPath = null
                        classes = mutableListOf()
                    }
                    "ActivatableClass" -> classes += of("ActivatableClassId") to of("ThreadingModel")
                    "Path" -> serverPath = p.nextText().trim()
                    "IconPath", "SmallImageURI", "BackgroundImageURI", "LargeBackgroundImageURI", "IconImageURI", "SmallIconImageURI", "Photo01ImageURI" -> {
                        val element = p.name
                        p.nextText().trim().takeIf { it.isNotEmpty() }?.let { pictures += element to it }
                    }
                }
            } else if (p.eventType == XmlPullParser.END_TAG && p.name == "InProcessServer") {
                serverPath?.takeIf { it.isNotEmpty() && classes.isNotEmpty() }?.let { servers += Server(it, classes) }
            }
            p.next()
        }
        return App(
            productId, publisherId, title, publisher, version, runtime, program, page, language, pictures, capabilities.distinct(),
            protocols.distinct(), servers, hasAgent,
        )
    }

    /** Without the braces, in small letters; empty if it is no id. */
    private fun id(raw: String): String =
        raw.trim('{', '}', ' ').lowercase(Locale.US).takeIf { Regex("[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}").matches(it) }.orEmpty()

    /** Why this one cannot be installed, or null. `has` answers whether the package has a file of that name at its top. */
    fun refusal(context: Context, app: App, has: (String) -> Boolean): String? = when {
        has(LICENCE_HEADER) -> context.getString(R.string.xap_store_file)
        app.productId.isEmpty() -> context.getString(R.string.xap_no_manifest)
        else -> null
    }

    /** Turns the folder with an unpacked XAP into one that can be registered. */
    fun prepare(context: Context, folder: File, fallbackTitle: String): Prepared {
        val old = WindowsFiles.findChildIgnoreCase(folder, MANIFEST) ?: throw IOException(context.getString(R.string.xap_no_manifest))
        val text = Manifests.read(old.inputStream())
        val app = parse(text)
        refusal(context, app) { WindowsFiles.findChildIgnoreCase(folder, it) != null }?.let { throw IOException(it) }
        val publisher = "CN=" + app.publisherId.ifEmpty { NO_ID }
        val manifest = WindowsFiles.findChildIgnoreCase(folder, "AppxManifest.xml")
        if (manifest != null && !app.isNative) {  // Silverlight 8.1 has both from the start
            val p = Manifests.parser(Manifests.read(manifest.inputStream()))
            while (p.eventType != XmlPullParser.END_DOCUMENT) {
                if (p.eventType == XmlPullParser.START_TAG && p.name == "Identity")
                    return Prepared(p.getAttributeValue(null, "Name").orEmpty(), p.getAttributeValue(null, "Publisher").orEmpty(), app)
                p.next()
            }
        }
        if (app.isNative) {
            val program = find(folder, app.program) ?: throw IOException(context.getString(R.string.xap_no_program, app.program))
            if (machine(program) != ARM32) throw IOException(context.getString(R.string.xap_not_arm))
            old.delete()
        } else {
            old.writeBytes(Manifests.encode(asVersion81(text)))
        }
        if ((app.isNative || app.isXna) && WindowsFiles.findChildIgnoreCase(folder, HOST_LIBRARY) == null) {
            context.assets.open(HOST_LIBRARY_ASSET).use { from -> File(folder, HOST_LIBRARY).outputStream().use { from.copyTo(it) } }
        }
        File(folder, "AppxManifest.xml").writeText(appxManifest(folder, app, title(folder, app, fallbackTitle), publisher), Charsets.UTF_8)
        return Prepared(app.productId, publisher, app)
    }

    /** The same manifest for the version 8.1, the only one that AGHost.exe is started for from a package. */
    private fun asVersion81(text: String): String {
        val root = Regex("<Deployment\\b[^>]*>").find(text) ?: return text
        val new = root.value
            .replace(Regex("""xmlns\s*=\s*("[^"]*"|'[^']*')"""), "xmlns=\"http://schemas.microsoft.com/windowsphone/2014/deployment\"")
            .replace(Regex("""AppPlatformVersion\s*=\s*("[^"]*"|'[^']*')"""), "AppPlatformVersion=\"8.1\"")
        return text.replaceRange(root.range, new)
    }

    private fun appxManifest(folder: File, app: App, title: String, publisher: String): String {
        fun picture(vararg elements: String): String? =
            elements.firstNotNullOfOrNull { e -> app.pictures.firstNotNullOfOrNull { (element, path) -> path.takeIf { element == e }?.let { usable(folder, it) } } }

        val icon = picture("IconPath", "SmallImageURI", "BackgroundImageURI", "IconImageURI") ?: plainPicture(folder)
        val medium = picture("BackgroundImageURI", "IconImageURI", "Photo01ImageURI") ?: icon
        val small = picture("SmallImageURI", "SmallIconImageURI") ?: medium
        val wide = picture("LargeBackgroundImageURI")
        val extensions = buildString {
            for (p in app.protocols) {
                val name = p.lowercase(Locale.US)
                if (Regex("[a-z][a-z0-9.+-]{1,38}").matches(name)) append("        <Extension Category=\"windows.protocol\"><Protocol Name=\"$name\" /></Extension>\n")
            }
            if (!app.isNative && app.hasAgent) append(
                "        <Extension Category=\"windows.backgroundTasks\" EntryPoint=\"AgHost.BackgroundTask\"><BackgroundTasks><Task Type=\"systemEvent\" /></BackgroundTasks></Extension>\n",
            )
        }
        val servers = app.servers.filter { find(folder, it.path) != null } +
            if (!app.isNative && app.hasAgent) listOf(Server(HOST_LIBRARY, listOf("AgHost.BackgroundTask" to "both"))) else emptyList()
        val program = if (app.isNative) app.program else "AGHost.exe"
        val entry = if (app.isNative) "${File(app.program.replace('\\', '/')).nameWithoutExtension}.App" else app.page.ifBlank { "MainPage.xaml" }
        val name = x(title)
        return buildString {
            append("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!-- Made by WinDroid from the app's $MANIFEST. -->\n")
            append("<Package xmlns=\"http://schemas.microsoft.com/appx/2010/manifest\" xmlns:m2=\"http://schemas.microsoft.com/appx/2013/manifest\" ")
            append("xmlns:m3=\"http://schemas.microsoft.com/appx/2014/manifest\" xmlns:mp=\"http://schemas.microsoft.com/appx/2014/phone/manifest\">\n")
            append("  <Identity Name=\"${app.productId}\" Publisher=\"${x(publisher)}\" Version=\"${version(app.version)}\" ProcessorArchitecture=\"arm\" />\n")
            append("  <mp:PhoneIdentity PhoneProductId=\"${app.productId}\" PhonePublisherId=\"${app.publisherId.ifEmpty { NO_ID }}\" />\n")
            append("  <Properties>\n    <DisplayName>$name</DisplayName>\n    <PublisherDisplayName>${x(app.publisher.ifBlank { "Windows Phone" }.take(256))}</PublisherDisplayName>\n")
            append("    <Logo>${x(icon)}</Logo>\n  </Properties>\n")
            append("  <Prerequisites>\n    <OSMinVersion>6.3.1</OSMinVersion>\n    <OSMaxVersionTested>6.3.1</OSMaxVersionTested>\n  </Prerequisites>\n")
            append("  <Resources>\n    <Resource Language=\"${language(app.language)}\" />\n  </Resources>\n")
            append("  <Applications>\n    <Application Id=\"App\" Executable=\"${x(program)}\" EntryPoint=\"${x(entry)}\">\n")
            append("      <m3:VisualElements DisplayName=\"$name\" Square150x150Logo=\"${x(medium)}\" Square44x44Logo=\"${x(icon)}\" Description=\"$name\" ")
            append("ForegroundText=\"light\" BackgroundColor=\"transparent\">\n        <m3:DefaultTile ")
            if (wide != null) append("Wide310x150Logo=\"${x(wide)}\" ")
            append("Square71x71Logo=\"${x(small)}\" />\n        <m3:SplashScreen Image=\"${x(icon)}\" BackgroundColor=\"#000000\" />\n      </m3:VisualElements>\n")
            if (extensions.isNotEmpty()) append("      <Extensions>\n$extensions      </Extensions>\n")
            append("    </Application>\n  </Applications>\n  <Capabilities>\n")
            for (c in capabilities(app)) append("    $c\n")
            append("  </Capabilities>\n")
            if (servers.isNotEmpty()) {
                append("  <Extensions>\n")
                for (s in servers) {
                    append("    <Extension Category=\"windows.activatableClass.inProcessServer\">\n      <InProcessServer>\n        <Path>${x(s.path)}</Path>\n")
                    for ((c, threads) in s.classes) {
                        val model = threads.takeIf { it == "STA" || it == "MTA" } ?: "both"
                        append("        <ActivatableClass ActivatableClassId=\"${x(c)}\" ThreadingModel=\"$model\" />\n")
                    }
                    append("      </InProcessServer>\n    </Extension>\n")
                }
                append("  </Extensions>\n")
            }
            append("</Package>\n")
        }
    }

    /** What Windows 10 calls the phone's capabilities. The names themselves go to setup.exe as well (`capabilities=`). */
    private fun capabilities(app: App): List<String> {
        val general = sortedSetOf<String>()
        val devices = sortedSetOf<String>()
        for (c in app.capabilities) when {
            c == "ID_CAP_NETWORKING" -> general += listOf("internetClientServer", "privateNetworkClientServer")
            c == "ID_CAP_MEDIALIB" -> general += listOf("musicLibrary", "picturesLibrary")
            c == "ID_CAP_MEDIALIB_AUDIO" -> general += "musicLibrary"
            c == "ID_CAP_MEDIALIB_PHOTO" -> general += "picturesLibrary"
            c == "ID_CAP_ISV_CAMERA" -> devices += "webcam"
            c == "ID_CAP_MICROPHONE" -> devices += "microphone"
            c == "ID_CAP_LOCATION" -> devices += "location"
            c == "ID_CAP_PROXIMITY" -> devices += "proximity"
        }
        return general.map { "<Capability Name=\"$it\" />" } + devices.map { "<DeviceCapability Name=\"$it\" />" }
    }

    private fun version(raw: String): String {
        val n = raw.split('.').map { (it.trim().toIntOrNull() ?: 0).coerceIn(0, 65535) }
        return List(4) { n.getOrElse(it) { 0 } }.joinToString(".")
    }

    private fun language(raw: String): String = raw.takeIf { Regex("[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8})*").matches(it) } ?: "en-US"

    private fun x(text: String): String = buildString {
        for (c in text) when (c) {
            '&' -> append("&amp;")
            '<' -> append("&lt;")
            '>' -> append("&gt;")
            '"' -> append("&quot;")
            else -> if (c >= ' ') append(c)
        }
    }

    private fun find(folder: File, path: String): File? {
        var at = folder
        for (part in path.replace('\\', '/').split('/').filter { it.isNotEmpty() && it != "." }) {
            if (part == "..") return null
            at = WindowsFiles.findChildIgnoreCase(at, part) ?: return null
        }
        return at.takeIf { it.isFile }
    }

    /** Windows takes no others, and refuses a package that names a picture it does not have. */
    private fun usable(folder: File, path: String): String? {
        val ends = path.substringAfterLast('.', "").lowercase(Locale.US)
        return if (ends in setOf("png", "jpg", "jpeg") && find(folder, path) != null) path.replace('/', '\\').trimStart('\\') else null
    }

    private fun plainPicture(folder: File): String {
        File(folder, PLAIN_PICTURE).outputStream().use {
            val b = Bitmap.createBitmap(150, 150, Bitmap.Config.ARGB_8888)
            b.compress(Bitmap.CompressFormat.PNG, 100, it)
            b.recycle()
        }
        return PLAIN_PICTURE
    }

    /** The title may stand in a library of the app, as "@AppResLib.dll,-100". */
    private fun title(folder: File, app: App, fallback: String): String {
        val m = Regex("""@([^,]+),\s*-?(\d+)""").matchEntire(app.title)
        val found = when {
            m == null -> app.title
            else -> find(folder, m.groupValues[1])?.let { dll -> m.groupValues[2].toIntOrNull()?.let { runCatching { string(dll.readBytes(), it) }.getOrNull() } }
        }
        return found?.trim().orEmpty().ifEmpty { fallback.trim().ifEmpty { app.productId } }.take(256).trim()
    }

    private const val ARM32 = 0x1C4

    private fun machine(program: File): Int {
        val head = ByteArray(4096)
        val n = program.inputStream().use { it.read(head) }
        val b = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN)
        if (n < 64 || b.getShort(0).toInt() != 0x5A4D) return 0
        val at = b.getInt(0x3C)
        return if (at in 0..n - 6 && b.getInt(at) == 0x4550) b.getShort(at + 4).toInt() and 0xFFFF else 0
    }

    /** A text of a library's string table, in the first language that it has. */
    internal fun string(file: ByteArray, wanted: Int): String? {
        val b = ByteBuffer.wrap(file).order(ByteOrder.LITTLE_ENDIAN)
        fun word(at: Int) = b.getShort(at).toInt() and 0xFFFF
        val pe = b.getInt(0x3C)
        val optional = pe + 24
        val directories = optional + if (word(optional) == 0x20B) 112 else 96
        val resources = b.getInt(directories + 8 * 2)
        val sections = optional + word(pe + 20)
        fun offset(rva: Int): Int? = (0 until word(pe + 6)).firstNotNullOfOrNull { i ->
            val s = sections + 40 * i
            val from = b.getInt(s + 12)
            if (rva >= from && rva < from + b.getInt(s + 16)) rva - from + b.getInt(s + 20) else null
        }
        if (resources == 0) return null
        val root = offset(resources) ?: return null
        // Of a directory: the entry with that number, or the first one.
        fun entry(directory: Int, number: Int?): Int? {
            val named = word(directory + 12)
            return (0 until named + word(directory + 14)).map { directory + 16 + 8 * it }
                .firstOrNull { number == null || b.getInt(it) == number }?.let { root + (b.getInt(it + 4) and 0x7FFFFFFF) }
        }
        val leaf = entry(root, 6)?.let { entry(it, wanted / 16 + 1) }?.let { entry(it, null) } ?: return null
        var at = offset(b.getInt(leaf)) ?: return null
        repeat(wanted % 16) { at += 2 + 2 * word(at) }
        val length = word(at)
        return String(file, at + 2, 2 * length, Charsets.UTF_16LE).takeIf { it.isNotBlank() }
    }
}
