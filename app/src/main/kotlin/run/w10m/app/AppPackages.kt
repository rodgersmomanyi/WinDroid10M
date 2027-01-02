package run.w10m.app

import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.security.MessageDigest

/** One of the phone's apps as Windows lists it. [id] is what Windows says when it is tapped, [stamp] what its pictures were made from. */
data class Listed(val key: String, val name: String, val small: String, val tile: String, val wide: String, val plate: String, val stamp: String) {
    val pictures get() = listOf(small, tile, wide)
    val id get() = id(key)

    /** Whether Windows would see no difference: an update of an app seldom changes its name or its icon. */
    fun looksLike(other: Listed) = copy(stamp = other.stamp) == other

    companion object {
        /** An Id in a manifest has letters and digits only, and the kernel takes no others (nt/android.cpp). The same for ever: pinned tiles have it. */
        fun id(key: String) = "A" + MessageDigest.getInstance("SHA-256").digest(key.toByteArray()).take(6).joinToString("") { "%02x".format(it) }
    }
}

/** Several apps in one package. [there]: Windows has taken this version. */
data class Group(val number: Int, val version: Int, val apps: List<Listed>, val there: Boolean = false) {
    val name get() = NAME + number

    companion object {
        const val NAME = "WinDroid.Android"

        /** What Windows makes of "CN=W10M". */
        const val PUBLISHER = "rsp95p9r8zdam"

        /** The package's PhoneProductId, for setup.exe to take away the mark of 0.8.1-beta2, with which it could not be uninstalled. */
        fun product(name: String) = MessageDigest.getInstance("SHA-256").digest(name.toByteArray()).take(16).joinToString("") { "%02x".format(it) }
            .replace(Regex("(.{8})(.{4})(.{4})(.{4})(.{12})"), "$1-$2-$3-$4-$5")
    }
}

/**
 * The packages by which Windows lists Android apps: docs/research/12-android-apps.md, section 2.
 *
 * Windows registers a folder with a manifest as it is, without a file that is packed and signed, and a manifest may name many apps. Both
 * save most of the time, and the second is needed besides: Windows takes no more than 20 packages from developers, ours and the
 * user's own together. On the other hand Windows does a whole package anew when one app in it changes, and a big one it does not even
 * replace. So there are a few packages of middling size.
 */
class AppPackages(drive: File) {
    private val programs = WindowsFiles.ensureChildIgnoreCase(WindowsFiles.ensureChildIgnoreCase(drive, "Data"), "Programs")
    val root = WindowsFiles.ensureChildIgnoreCase(programs, FOLDER)
    private val list = File(root, "list.json")

    /** Windows has a folder there for each version of a package that is installed. */
    val installed: File? = listOf("Data", "ProgramData", "Microsoft", "Windows", "AppRepository", "Packages")
        .fold(drive as File?) { dir, name -> dir?.let { WindowsFiles.findChildIgnoreCase(it, name) } }

    fun folder(g: Group) = File(root, "${g.number}")
    fun windowsPath(g: Group) = "C:\\Data\\Programs\\$FOLDER\\${g.number}"

    /**
     * The versions of our packages that Windows has, by the package's number. Of a version that was replaced it leaves the folder, with
     * nothing in it but another empty one; those go away here, for there would be one more with each change.
     */
    fun versions(): Map<Int, List<Int>> = installed?.listFiles().orEmpty().mapNotNull { at ->
        val (number, version) = PACKAGE.matchEntire(at.name)?.destructured ?: return@mapNotNull null
        val within = at.listFiles().orEmpty()
        if (within.none { it.isFile }) {
            within.forEach { it.delete() } // only what is empty
            at.delete()
            return@mapNotNull null
        }
        (number.toIntOrNull() ?: return@mapNotNull null) to (version.toIntOrNull() ?: 0)
    }.groupBy({ it.first }, { it.second })

    /** What was written last. A drive that was made anew has none, and so everything begins from the start there. */
    fun read(): List<Group> = try {
        val all = JSONObject(list.readText())
        // Each app stays in its package, or its tile would leave Start; but Windows is to have the package anew.
        val old = all.getInt("format") != FORMAT
        all.getJSONArray("groups").objects().map { g ->
            val apps = g.getJSONArray("apps").objects().map {
                Listed(it.getString("key"), it.getString("name"), it.getString("small"), it.getString("tile"), it.optString("wide"), it.getString("plate"), it.getString("stamp"))
            }
            Group(g.getInt("number"), if (old) 0 else g.getInt("version"), apps, g.getBoolean("there") && !old)
        }
    } catch (e: Exception) { // there is none, or it was cut off
        emptyList()
    }

    private fun JSONArray.objects() = (0 until length()).map { getJSONObject(it) }

    fun write(groups: List<Group>) {
        val all = JSONArray(groups.map { g ->
            JSONObject().put("number", g.number).put("version", g.version).put("there", g.there).put("apps", JSONArray(g.apps.map {
                JSONObject().put("key", it.key).put("name", it.name).put("small", it.small).put("tile", it.tile).put("wide", it.wide).put("plate", it.plate).put("stamp", it.stamp)
            }))
        })
        put(list, JSONObject().put("format", FORMAT).put("groups", all).toString().toByteArray())
    }

    /** What one of the groups has already of an app: nothing is made twice. */
    fun has(g: Group, app: Listed) = File(folder(g), PICTURES).let { at -> app.pictures.all { File(at, it).isFile } }

    /** The group's folder: the pictures, those that were just made or lie elsewhere; the program that a manifest has to name; the manifest. */
    fun write(g: Group, made: Map<String, ByteArray>) {
        val to = File(folder(g), PICTURES)
        for (name in g.apps.flatMap { it.pictures }.distinct()) {
            val at = File(to, name)
            if (at.isFile) continue
            put(at, made[name] ?: root.walk().maxDepth(3).firstOrNull { it.name == name && it.isFile }?.readBytes() ?: throw IOException("no picture $name"))
        }
        // Windows asks only that there is a file. The kernel makes no process of it (nt/android.cpp), so it need not be a program.
        File(folder(g), PROGRAM).let { if (!it.isFile) put(it, "Android opens this app: WinDroid, docs/research/12-android-apps.md\r\n".toByteArray()) }
        put(File(folder(g), "AppxManifest.xml"), manifest(g).toByteArray())
    }

    /** Takes away what no group needs any more. Only when Windows has the new versions: until then it shows what is in the old ones. */
    fun tidy(groups: List<Group>) {
        val wanted = groups.associateBy { "${it.number}" }
        for (f in root.listFiles().orEmpty()) {
            if (!f.isDirectory) continue
            val names = wanted[f.name]?.apps?.flatMapTo(HashSet()) { it.pictures }
            if (names == null) f.deleteRecursively() else File(f, PICTURES).listFiles().orEmpty().forEach { if (it.name !in names) it.delete() }
        }
        if (groups.isEmpty()) root.deleteRecursively()
    }

    /** A file is there as a whole or not at all, also if Android ends the app now. */
    private fun put(to: File, bytes: ByteArray) {
        to.parentFile?.mkdirs()
        val new = File(to.path + ".new")
        new.writeBytes(bytes)
        if (!new.renameTo(to)) throw IOException("$to")
    }

    companion object {
        const val FOLDER = "W10MAndroid" // and nt/android.cpp
        private const val PROGRAM = "android.exe" // and nt/android.cpp
        private const val PICTURES = "i"

        /** Another one than before: then all packages are written and registered anew. 3: they can be uninstalled in Windows, which 2 had forbidden. 4: they have wide tiles. */
        private const val FORMAT = 4
        private val PACKAGE = Regex("""${Regex.escape(Group.NAME)}(\d+)_1\.0\.(\d+)\.0_arm64__${Group.PUBLISHER}""", RegexOption.IGNORE_CASE)

        /**
         * So many packages at most. Windows allows 20 of developers in all, and with 20 it takes no newer version of one either. Four are
         * Microsoft's own in this image, seven our apps: with these there are 19. For more of the user's own these make room.
         */
        const val MOST = 8

        /** Windows takes no manifest that names more (measured: 100 are taken, 101 are 0x80080204). */
        const val FULL = 100

        /**
         * Of a package it has Windows takes a newer version only if its apps weigh less than some 65,500 together, or else it says
         * 0x80073CF6; a new package may be as heavy as it likes. Measured: 21 apps with names of 12 letters if all have other pictures than
         * before, 17 with names of 100. So [LIGHT] is what can always be changed; about 21 apps. The weights are what fits those measurements.
         */
        const val LIGHT = 63_000
        private const val LIMIT = 65_500
        private fun weight(a: Listed, redrawn: Boolean = true) = 1980 + 8 * a.name.length + 2 * minOf(a.name.length, 40) + if (redrawn) 880 else 0

        /** Whether Windows will not take [new] in the place of [old], but only after [old] was removed; the pinned tiles go with it. */
        fun tooMuch(old: Group, new: Group): Boolean {
            val had = old.apps.associateBy { it.key }
            return new.apps.sumOf { a -> weight(a, had[a.key]?.pictures != a.pictures) } > LIMIT
        }

        /**
         * Where each app goes. Who is in a group stays there, for a tile that is pinned to Start belongs to the package; but some leave a
         * group that is too heavy if there is room elsewhere. A new one goes to the smallest group, which costs Windows the least. When there
         * are too many for light groups, as few as possible are heavy. Groups come back empty when nothing is left in them.
         */
        fun arrange(old: List<Group>, want: List<Listed>, most: Int = MOST): List<Group> {
            fun next(from: List<Group>) = (0..maxOf(most, from.size)).asSequence().map { spread(from, want, most, it) }.first { all -> all.sumOf { it.apps.size } == want.size }
            // Seldom a second look finds a lighter way. It is taken now, or else Windows would have to do it all again the next time.
            return generateSequence(next(old), ::next).zipWithNext().take(4).let { steps -> steps.firstOrNull { (a, b) -> a == b } ?: steps.last() }.second
        }

        /** As many of [want] as there is room for if only so many groups may be [heavy]: those that are the biggest already. */
        private fun spread(old: List<Group>, want: List<Listed>, most: Int, heavy: Int): List<Group> {
            val left = want.associateByTo(LinkedHashMap()) { it.key }
            fun fill(g: Group, keys: List<String>, weight: Int): Group {
                val apps = ArrayList(g.apps)
                var has = apps.sumOf { weight(it) }
                for (key in keys) {
                    val app = left[key] ?: continue
                    has += weight(app)
                    if (apps.size >= FULL || has > weight) break
                    apps += app
                    left -= key
                }
                return g.copy(apps = apps)
            }
            val may = old.sortedByDescending { it.apps.size }.take(heavy)
            val groups = old.mapTo(ArrayList()) { g ->
                val keys = g.apps.map { it.key }
                // A little more than light is taken as well, and no app has to move for it.
                val stays = keys.sumOf { key -> left[key]?.let { weight(it) } ?: 0 } <= LIMIT
                fill(g.copy(apps = emptyList()), keys, if (stays || g in may) Int.MAX_VALUE else LIGHT)
            }
            for (i in groups.indices.sortedBy { groups[it].apps.size }) groups[i] = fill(groups[i], left.keys.toList(), LIGHT)
            while (left.isNotEmpty() && groups.size < most) {
                groups += fill(Group(generateSequence(1) { it + 1 }.first { n -> groups.none { it.number == n } }, 0, emptyList()), left.keys.toList(), LIGHT)
            }
            for (i in groups.indices.sortedByDescending { groups[it].apps.size }.take(heavy)) groups[i] = fill(groups[i], left.keys.toList(), Int.MAX_VALUE)
            return groups
        }

        /** A name as a manifest may have it: XML's characters only, no blanks at its ends, and nothing that Windows would look up. */
        fun name(label: CharSequence): String {
            val out = StringBuilder()
            var i = 0
            while (i < label.length && out.length < 200) {
                val c = Character.codePointAt(label, i)
                i += Character.charCount(c)
                when {
                    Character.isWhitespace(c) || Character.isSpaceChar(c) -> if (out.isNotEmpty() && out.last() != ' ') out.append(' ')
                    // Signs that nobody sees are in some names, to sort them; Windows would show boxes.
                    Character.getType(c).toByte() in UNSEEN || c == 0xFFFE || c == 0xFFFF -> Unit
                    else -> out.appendCodePoint(c)
                }
            }
            return out.trim().toString().let { if (it.startsWith("ms-resource:", ignoreCase = true)) it.substring(12) else it }
        }

        private val UNSEEN = setOf(Character.CONTROL, Character.FORMAT, Character.SURROGATE, Character.PRIVATE_USE, Character.UNASSIGNED)

        /** The name of a picture is that of its contents: Windows sees another picture only under another name. */
        fun pictureName(bytes: ByteArray, ends: String) = MessageDigest.getInstance("SHA-256").digest(bytes).take(8).joinToString("") { "%02x".format(it) } + ends

        /** Not more than so many characters, and no half of one at the end. */
        private fun short(name: String, most: Int) = if (name.length <= most) name else name.substring(0, if (name[most - 1].isHighSurrogate()) most - 1 else most).trim()

        private fun xml(s: String) = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;")

        fun manifest(g: Group): String {
            val apps = g.apps.joinToString("") { a ->
                val name = xml(a.name)
                """
    <Application Id="${a.id}" Executable="$PROGRAM" EntryPoint="Android.${a.id}">
      <uap:VisualElements DisplayName="$name" Description="$name" BackgroundColor="${a.plate}" Square150x150Logo="$PICTURES\${a.tile}" Square44x44Logo="$PICTURES\${a.small}">
        <uap:DefaultTile Square71x71Logo="$PICTURES\${a.small}" Wide310x150Logo="$PICTURES\${a.wide}" ShortName="${xml(short(a.name, 40))}"><uap:ShowNameOnTiles><uap:ShowOn Tile="square150x150Logo" /><uap:ShowOn Tile="wide310x150Logo" /></uap:ShowNameOnTiles></uap:DefaultTile>
        <uap:SplashScreen Image="$PICTURES\${a.small}" />
      </uap:VisualElements>
    </Application>"""
            }
            return """<?xml version="1.0" encoding="utf-8"?>
<!-- Made by WinDroid: the phone's Android apps, for Windows' list. -->
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10" xmlns:mp="http://schemas.microsoft.com/appx/2014/phone/manifest" xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10" IgnorableNamespaces="uap mp">
  <Identity Name="${g.name}" Publisher="CN=W10M" Version="1.0.${g.version}.0" ProcessorArchitecture="arm64" />
  <mp:PhoneIdentity PhoneProductId="${Group.product(g.name)}" PhonePublisherId="00000000-0000-0000-0000-000000000000" />
  <Properties><DisplayName>Android ${g.number}</DisplayName><PublisherDisplayName>WinDroid</PublisherDisplayName><Logo>$PICTURES\${g.apps.first().small}</Logo></Properties>
  <Dependencies><TargetDeviceFamily Name="Windows.Universal" MinVersion="10.0.14393.0" MaxVersionTested="10.0.15254.0" /></Dependencies>
  <Resources><Resource Language="en-US" /></Resources>
  <Applications>$apps
  </Applications>
</Package>
"""
        }
    }
}
