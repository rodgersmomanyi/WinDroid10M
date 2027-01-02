package run.w10m.app

import android.graphics.Rect
import android.net.LocalSocket
import android.net.LocalSocketAddress
import android.system.Os
import java.io.ByteArrayOutputStream
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException

/** The kernel's screen: memory it shares, with 4 bytes for a pixel, blue first, and lines that are `stride` bytes apart. */
class Frame(val width: Int, val height: Int, val stride: Int, val memory: ByteBuffer) {
    init {
        require(width > 0 && height > 0 && stride >= width * 4 && memory.isDirect && memory.capacity() >= stride.toLong() * height) { "a frame of $width x $height" }
    }
}

/**
 * The app's end of the kernel's session socket. The protocol is in kernel/src/win32k/host.cpp: lines of text; the
 * frame's memory comes as a descriptor with the line that describes it, and input goes the other way.
 */
class Link(private val name: String, private var width: Int, private var height: Int, private val listener: Listener, private val sound: Sound) {
    /** Called on a thread of the link. */
    interface Listener {
        /** The frame is there, or this part of it has changed. */
        fun onFrame(frame: Frame, part: Rect?)

        /** What Windows wants of the phone's cameras; see [Camera.take]. The descriptor is the listener's from now on. */
        fun onCamera(line: String, memory: FileDescriptor?)

        /** Whether a Windows program records; see [Microphone.take]. The descriptor is the listener's from now on. */
        fun onMicrophone(line: String, memory: FileDescriptor?)

        /** A Windows program wants to see a film; see [Films.take]. The descriptor is the listener's from now on. */
        fun onFilms(memory: FileDescriptor?)

        /** What Windows wants of the phone's Wi-Fi; see [Wifi.take]. */
        fun onWifi(line: String)

        /** An Android app was tapped in Windows, see [AndroidApps.open], or App Settings. */
        fun onAndroidApp(id: String)

        /** Windows wants the phone to vibrate, or to stop; see [Motor.take]. */
        fun onMotor(line: String)

        /** Requested sampling intervals, in the order of the Android sensor inventory. */
        fun onSensors(from: Link, intervals: String)

        /** Windows' colours: see [Colors]. */
        fun onColors(light: Boolean, accent: Int)

        /** The connection has ended. */
        fun onGone(from: Link)

        /** Windows was shut down, or is to start again. */
        fun onEnded(restart: Boolean)

        /** Bridge request from Windows guest to open a URL in Chromium. */
        fun onOpenUrl(url: String) {}

        /** Bridge request from a W10M Start tile WebApp bridge (webapp.exe). */
        fun onOpenWebApp(appId: String, url: String) {}

        /** W10M switched away from a Coherence WebApp bridge (webapp.exe hidden). */
        fun onHideWebApp(appId: String) {}

        /** W10M hardware/nav Back button was pressed while a Coherence WebApp bridge was active. */
        fun onWebAppBack(appId: String) {}

        /** W10M status bar and navigation bar heights reported in permille (0..400). */
        fun onWebAppBounds(topPermille: Int, bottomPermille: Int) {}

        /** Bridge request to open App Store+. */
        fun onOpenStore(query: String) {}

        /** Bridge request to open or share a file from Windows. */
        fun onShareFile(hostPath: String) {}

        /** Clipboard text sent from Windows 10 Mobile to Android. */
        fun onWindowsClipboard(text: String) {}
    }

    // One thread writes, so that input arrives in order and nothing waits on the main thread.
    private val out = Executors.newSingleThreadExecutor()
    @Volatile private var open = true
    @Volatile private var socket: LocalSocket? = null

    /** The last line of each kind that tell() was given: a kernel that connects later hears it as well. */
    private val told = LinkedHashMap<Char, String>()
    private class Update(var text: String)
    private val updates = mutableMapOf<Char, Update>()

    init {
        Thread(::run, "link").start()
    }

    fun close() {
        open = false
        out.shutdownNow()
        // shutdown() wakes the reading thread; close() alone does not.
        runCatching { socket?.shutdownInput() }
        runCatching { socket?.close() }
    }

    /** The size of the view that shows the screen; 0, 0 when nobody sees it. */
    @Synchronized
    fun size(w: Int, h: Int) {
        if (w == width && h == height) return
        width = w
        height = h
        send(hello())
    }

    /** All fingers of one moment, each as `finger state x y`; the states are in docs/research/08-input.md. */
    fun touch(ms: Long, fingers: List<String>) = send("T $ms ${fingers.size}" + fingers.joinToString("") { " $it" })

    /** Something that lasts: the battery, the network, the time zone (Device). The first letter is its kind. */
    fun tell(line: String) {
        synchronized(this) { told[line[0]] = line }
        send(line)
    }

    /** Something of this moment only, like `W back`: it does not take the place of the last line of its kind. */
    fun sendLine(line: String) = send(line)

    fun key(code: Int, down: Boolean) = send("k $code ${if (down) 1 else 0}")

    /** WinDroid10M bidirectional bridge command (e.g. CLIP <escaped>). */
    fun bridge(command: String) = send("bridge $command")

    /** Starts a program, as `program<TAB>argument...`. */
    fun start(program: String) = send("r\t$program")

    /** Windows shuts down, and says `x 0` at the end of it. */
    fun turnOff() = send("X")

    // Keep at most one pending update per sensor. A slow kernel must not accumulate
    // stale motion history or put a long queue of sensor events ahead of touch input.
    @Synchronized
    internal fun sample(line: String) {
        if (line == "M clear" || line == "M off") {
            updates.clear()
            if (line == "M off") told['M'] = line
            return send(line)
        }
        val target = socket ?: return
        val key = line[2] // M 0 through M 8
        updates[key]?.let { it.text = line; return }
        val entry = Update(line)
        updates[key] = entry
        try {
            out.execute {
                val text = synchronized(this) {
                    if (updates[key] !== entry) return@execute
                    updates.remove(key)
                    entry.text
                }
                if (target === socket) runCatching { target.outputStream.write("$text\n".toByteArray()) }
            }
        } catch (_: RejectedExecutionException) {
            updates.remove(key)
        }
    }

    @Synchronized
    private fun hello() = "z $width $height"

    private fun send(line: String) {
        try {
            out.execute {
                // Before there is a connection nothing is lost by dropping it: run() says the size then.
                runCatching { socket?.outputStream?.write("$line\n".toByteArray()) }
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun run() {
        var reconnect = false
        while (open) {
            val s = LocalSocket(LocalSocket.SOCKET_STREAM)
            try {
                s.connect(LocalSocketAddress(name, LocalSocketAddress.Namespace.ABSTRACT))
                // Under the lock: a line told meanwhile is either among these or finds the socket.
                synchronized(this) {
                    val reset = if (reconnect && told.containsKey('M')) listOf("M clear") else emptyList()
                    s.outputStream.write((listOf(hello()) + reset + told.values).joinToString("") { "$it\n" }.toByteArray())
                    socket = s
                    reconnect = true
                }
                read(s)
            } catch (_: IOException) {
                // The kernel is still starting, or has ended; Session knows which.
            } finally {
                if (socket != null) {
                    synchronized(this) {
                        socket = null
                        updates.clear()
                    }
                    listener.onGone(this)
                }
                sound.gone()
                runCatching { s.close() }
            }
            if (open) Thread.sleep(50)
        }
    }

    private fun read(s: LocalSocket) {
        val line = ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        // Lines without a descriptor may come before one with, in the same read; nothing comes after it. So it belongs to the
        // last line that began there, which ends with the read or in the next one.
        var pending: FileDescriptor? = null
        while (open) {
            val n = s.inputStream.read(buffer)
            if (n <= 0) return
            var fresh = s.ancillaryFileDescriptors?.firstOrNull()
            for (i in 0 until n) {
                if (buffer[i] != '\n'.code.toByte()) {
                    line.write(buffer[i].toInt())
                    continue
                }
                val text = line.toString()
                line.reset()
                val descriptor = pending ?: fresh.takeIf { i == n - 1 }
                if (descriptor === fresh) fresh = null
                pending = null
                if (text.startsWith("f ")) {
                    map(text, descriptor ?: throw IOException("a frame without its memory"))
                } else if (text.startsWith("c ")) {
                    listener.onCamera(text, descriptor)
                } else if (text.startsWith("R ")) {
                    listener.onMicrophone(text, descriptor)
                } else if (text.startsWith("F ")) {
                    listener.onFilms(descriptor)
                } else if (text == "a +") {
                    sound.louder()
                } else if (text.startsWith("a ")) { // "a 1": Windows begins to play, "a 0": it stops
                    descriptor?.let(sound::memory)
                    sound.plays(text == "a 1")
                } else {
                    descriptor?.let { runCatching { Os.close(it) } } // nobody knows it
                    take(text)
                }
            }
            fresh?.let { pending = it }
        }
    }

    private var frame: Frame? = null

    private fun map(line: String, descriptor: FileDescriptor) {
        val (width, height, stride, start) = line.split(" ").drop(1).map { it.toInt() }
        try {
            val all = FileInputStream(descriptor).channel.map(FileChannel.MapMode.READ_ONLY, 0, start + stride.toLong() * height)
            all.position(start)
            Frame(width, height, stride, all.slice()).let {
                frame = it
                listener.onFrame(it, null)
            }
        } finally {
            Os.close(descriptor)
        }
    }

    private fun unescapeBridge(raw: String): String {
        val sb = StringBuilder(raw.length)
        var i = 0
        while (i < raw.length) {
            val c = raw[i]
            if (c == '\\' && i + 1 < raw.length) {
                when (raw[i + 1]) {
                    'n' -> { sb.append('\n'); i += 2; continue }
                    '\\' -> { sb.append('\\'); i += 2; continue }
                }
            }
            sb.append(c)
            i++
        }
        return sb.toString()
    }

    private fun take(line: String) {
        when {
            line.startsWith("d ") -> frame?.let { f ->
                val (x, y, w, h) = line.split(" ").drop(1).map { it.toInt() }
                listener.onFrame(f, Rect(x, y, x + w, y + h).apply { if (!intersect(0, 0, f.width, f.height)) setEmpty() })
            }
            line.startsWith("x ") -> listener.onEnded(line != "x 0")
            line.startsWith("s W ") -> listener.onWifi(line.substring(2))
            line.startsWith("s A ") -> listener.onAndroidApp(line.substring(4))
            line.startsWith("M ") -> listener.onSensors(this, line.drop(2))
            line.startsWith("t ") -> line.split(" ").let { listener.onColors(it[1] == "1", it[2].toInt() or (0xFF shl 24)) }
            line.startsWith("V ") -> listener.onMotor(line)
            line.startsWith("s open ") -> {
                val arg = line.removePrefix("s open ").trim()
                if (arg.startsWith("http://") || arg.startsWith("https://")) listener.onOpenUrl(arg)
                else if (arg.isNotEmpty()) listener.onShareFile(arg)
            }
            line.startsWith("s share ") -> {
                val arg = line.removePrefix("s share ").trim()
                if (arg.isNotEmpty()) listener.onShareFile(arg)
            }
            line.startsWith("s webapp ") -> {
                val rest = line.removePrefix("s webapp ").trim()
                val sp = rest.indexOf(' ')
                if (sp > 0) listener.onOpenWebApp(rest.substring(0, sp), rest.substring(sp + 1).trim())
                else if (rest.isNotEmpty()) listener.onOpenWebApp(rest, "")
            }
            line.startsWith("s webapp_hide ") -> {
                val appId = line.removePrefix("s webapp_hide ").trim()
                if (appId.isNotEmpty()) listener.onHideWebApp(appId)
            }
            line.startsWith("s webapp_back ") -> {
                val appId = line.removePrefix("s webapp_back ").trim()
                if (appId.isNotEmpty()) listener.onWebAppBack(appId)
            }
            line.startsWith("s webapp_bounds ") -> {
                val parts = line.removePrefix("s webapp_bounds ").trim().split(' ')
                val top = parts.getOrNull(0)?.toIntOrNull()
                val bottom = parts.getOrNull(1)?.toIntOrNull()
                if (top != null && bottom != null && top in 0..400 && bottom in 0..400) {
                    listener.onWebAppBounds(top, bottom)
                }
            }
            line == "s store" -> listener.onOpenStore("")
            line.startsWith("s store ") -> listener.onOpenStore(line.removePrefix("s store ").trim())
            line.startsWith("s clip ") -> listener.onWindowsClipboard(unescapeBridge(line.removePrefix("s clip ")))
            line.startsWith("p ") -> listener.onWindowsClipboard(unescapeBridge(line.removePrefix("p ")))
            // The rest is for desktop programs: the caret, the clipboard, a list of windows, sound recording.
        }
    }
}
