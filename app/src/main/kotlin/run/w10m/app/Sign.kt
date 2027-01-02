package run.w10m.app

import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import java.util.zip.Deflater
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

/**
 * What Windows 10 Mobile's own apps have for an icon: a white sign on a plate of one colour, the user's accent. This makes one of an
 * Android icon: docs/research/12-android-apps.md, section 5. Nothing of Android is needed here, only pictures as [EDGE] x [EDGE] numbers.
 *
 * [ink]: how opaque the white is at each place, 0 to 1. [plate]: the colour that the icon itself has behind its sign, or in it.
 */
class Sign(val ink: FloatArray, val plate: Int?) {
    /** The sign, in the middle of a picture that is [size] high, and [share] of that large; the rest is to be seen through. */
    fun png(size: Int, share: Float, wide: Int = size): ByteArray {
        val (left, top, right, bottom) = box()
        val (w, h) = right - left to bottom - top
        // What fills its box, such as a disc, looks larger than strokes that reach as far.
        val full = ink.sum() / (w * h)
        val scale = max(w, h) / (size * share * (1.1f - 0.2f * full))
        val (x0, y0) = (left + right) / 2f - wide / 2f * scale to (top + bottom) / 2f - size / 2f * scale
        val line = 1 + 2 * wide
        val rows = ByteArray(size * line)
        val fine = max(1, Math.round(scale * 1.5f)) // so many samples each way for one pixel
        for (y in 0 until size) {
            val row = y * line
            for (x in 0 until wide) {
                var sum = 0f
                for (j in 0 until fine) for (i in 0 until fine) sum += at(x0 + (x + (i + 0.5f) / fine) * scale, y0 + (y + (j + 0.5f) / fine) * scale)
                rows[row + 1 + 2 * x] = -1
                rows[row + 2 + 2 * x] = Math.round(sum / (fine * fine) * 255).toByte()
            }
        }
        return png(wide, size, rows)
    }

    /** Between the four numbers around that place. */
    private fun at(x: Float, y: Float): Float {
        val (u, v) = x - 0.5f to y - 0.5f
        val (i, j) = Math.floor(u.toDouble()).toInt() to Math.floor(v.toDouble()).toInt()
        val (a, b) = u - i to v - j
        fun ink(i: Int, j: Int) = if (i in 0 until EDGE && j in 0 until EDGE) ink[j * EDGE + i] else 0f
        return (ink(i, j) * (1 - a) + ink(i + 1, j) * a) * (1 - b) + (ink(i, j + 1) * (1 - a) + ink(i + 1, j + 1) * a) * b
    }

    private data class Box(val left: Int, val top: Int, val right: Int, val bottom: Int)

    /** Where the sign is: a few faint specks do not count. */
    private fun box(): Box {
        val (rows, columns) = FloatArray(EDGE) to FloatArray(EDGE)
        for (i in ink.indices) if (ink[i] > 0.15f) {
            rows[i / EDGE] += ink[i]
            columns[i % EDGE] += ink[i]
        }
        fun ends(of: FloatArray) = of.indexOfFirst { it > 1 }.coerceAtLeast(0) to (of.indexOfLast { it > 1 } + 1).let { if (it == 0) EDGE else it }
        val (left, right) = ends(columns)
        val (top, bottom) = ends(rows)
        return Box(left, top, right, bottom)
    }

    companion object {
        const val EDGE = 288

        /** Whether launchers show this place of an adaptive icon: they cut it to a circle, or to something not much larger. */
        private val seen = BooleanArray(EDGE * EDGE) {
            val (x, y) = it % EDGE + 0.5f - EDGE / 2f to it / EDGE + 0.5f - EDGE / 2f
            x * x + y * y <= EDGE * EDGE * 0.26f
        }

        private fun alpha(c: Int) = (c ushr 24) / 255f

        /** The layer that an app has for icons of one colour (Android 13). Only its opacity counts. */
        fun single(layer: IntArray) = sign(FloatArray(layer.size) { if (seen[it]) alpha(layer[it]) else 0f }, null)

        /** An icon of two layers. */
        fun layered(fore: IntArray, ground: IntArray): Sign? {
            val both = IntArray(fore.size) { over(fore[it], ground[it]) }
            val covered = fore.indices.sumOf { if (seen[it]) alpha(fore[it]).toDouble() else 0.0 } / seen.count { it }
            // Some draw all of it in one of the layers.
            if (covered > 0.9 || covered < 0.01) return whole(both)
            val even = Plane.of(ground) { seen[it] }?.takeIf { it.misses < 0.05f } ?: return free(IntArray(fore.size) { if (seen[it]) fore[it] else 0 })
            return onPlate(both, even, FloatArray(fore.size) { if (seen[it]) alpha(fore[it]) else 0f }) ?: whole(both)
        }

        /** An icon of one picture: a sign with a plate that has some shape, or a sign alone. */
        fun whole(icon: IntArray): Sign? {
            val deep = depths(icon)
            val inside = deep.count { it > 0 }
            if (inside == 0) return null
            val rows = (0 until EDGE).filter { y -> (0 until EDGE).any { deep[y * EDGE + it] > 0 } }
            val columns = (0 until EDGE).filter { x -> (0 until EDGE).any { deep[it * EDGE + x] > 0 } }
            val (w, h) = columns.last() - columns.first() + 1 to rows.last() - rows.first() + 1
            // A disc fills 79 % of its box, and what has round corners more.
            if (min(w, h) < 0.6f * max(w, h) || inside < 0.7f * w * h) return free(icon)
            val edge = max(w, h)
            val plate = Plane.of(icon) { deep[it] > 0.03f * edge && deep[it] < 0.09f * edge } ?: return null
            if (plate.misses > 0.07f) return null
            return onPlate(icon, plate, FloatArray(icon.size) { ((deep[it] - 0.03f * edge) / 3).coerceIn(0f, 1f) })
        }

        /** The usual colour along the end of a shape, and how much of the square around it the shape fills. */
        fun rim(icon: IntArray): Pair<Int, Float> {
            val deep = depths(icon)
            val some = deep.indices.filter { deep[it] > 0.02f * EDGE && deep[it] < 0.06f * EDGE }
            if (some.isEmpty()) return (0xFF shl 24) to 0f
            val inside = deep.indices.filter { deep[it] > 0 }
            val high = inside.last() / EDGE - inside.first() / EDGE + 1
            val wide = inside.maxOf { it % EDGE } - inside.minOf { it % EDGE } + 1
            return (0..2).fold(0xFF) { all, k -> all shl 8 or some.map { icon[it] shr 16 - 8 * k and 255 }.sorted()[some.size / 2] } to inside.size.toFloat() / (high * wide)
        }

        /** What differs from the plate is the sign. [where]: how much of what is there counts. */
        private fun onPlate(icon: IntArray, plate: Plane, where: FloatArray): Sign? {
            val far = FloatArray(icon.size) { if (where[it] > 0) plate.distance(it, icon[it]) * min(1f, where[it] * 2) else 0f }
            // The farthest colours become white, those between that and the plate let some of it through. Shadows are no part of the sign.
            val most = far.filter { it > 0.1f }.sorted().let { if (it.size < 100) return null else it[it.size * 3 / 4] }
            val none = max(0.05f, 0.18f * most)
            return sign(FloatArray(icon.size) { ((far[it] - none) / (0.8f * most - none)).coerceIn(0f, 1f) }, plate(plate.middle, icon, where))
        }

        /** A sign without a plate. Light and dark in it stay to be told apart. */
        private fun free(icon: IntArray): Sign? {
            val light = icon.filter { it ushr 24 > 200 }.map(::luma).sorted()
            if (light.size < 100) return null
            val (low, high) = light[light.size / 10] to light[light.size * 9 / 10]
            val ink = FloatArray(icon.size) {
                alpha(icon[it]) * if (high - low < 0.12f) 1f else 0.35f + 0.65f * ((luma(icon[it]) - low) / (high - low)).coerceIn(0f, 1f)
            }
            return sign(ink, plate(null, icon, null))
        }

        /** Nothing, or nearly all: no sign that anybody would know. */
        private fun sign(ink: FloatArray, plate: Int?): Sign? = (ink.sum() / (EDGE * EDGE)).let { if (it < 0.01f || it > 0.62f) null else Sign(ink, plate) }

        /** A colour on which white can be seen: that of the plate, or the one that most of the sign's strong colours are close to. */
        private fun plate(own: Int?, icon: IntArray, where: FloatArray?): Int? {
            if (own != null && luma(own) < 0.72f) return own
            val sums = Array(12) { FloatArray(4) }
            for (i in icon.indices step 3) {
                val c = icon[i]
                if (c ushr 24 < 200 || where != null && where[i] < 0.5f) continue
                val (r, g, b) = Triple(c shr 16 and 255, c shr 8 and 255, c and 255)
                val (most, least) = max(r, max(g, b)) to min(r, min(g, b))
                val strong = (most - least) / 255f
                if (strong < 0.25f) continue
                val hue = when (most) { r -> (g - b).toFloat() / (most - least) + 6; g -> (b - r).toFloat() / (most - least) + 8; else -> (r - g).toFloat() / (most - least) + 10 }
                sums[(hue * 2).toInt() % 12].let { it[0] += r * strong; it[1] += g * strong; it[2] += b * strong; it[3] += strong }
            }
            val best = sums.maxBy { it[3] }
            if (best[3] < 30) return own?.let { dark(it) }
            return dark((best[0] / best[3]).toInt() shl 16 or ((best[1] / best[3]).toInt() shl 8) or (best[2] / best[3]).toInt())
        }

        /** The same colour, as dark as it has to be behind white. */
        private fun dark(c: Int): Int {
            val f = min(1f, 0.6f / max(0.01f, luma(c)))
            return ((c shr 16 and 255) * f).toInt() shl 16 or (((c shr 8 and 255) * f).toInt() shl 8) or ((c and 255) * f).toInt()
        }

        private fun luma(c: Int) = (0.299f * (c shr 16 and 255) + 0.587f * (c shr 8 and 255) + 0.114f * (c and 255)) / 255

        private fun over(c: Int, under: Int): Int {
            val a = c ushr 24
            fun mix(shift: Int) = ((c shr shift and 255) * a + (under shr shift and 255) * (255 - a) + 127) / 255 shl shift
            return 0xFF shl 24 or mix(16) or mix(8) or mix(0)
        }

        /** How far each place is from the end of the shape, in pixels, about; 0 outside of it. */
        private fun depths(icon: IntArray): FloatArray {
            val d = FloatArray(icon.size) { if (icon[it] ushr 24 >= 128) 1e6f else 0f }
            fun at(x: Int, y: Int) = if (x in 0 until EDGE && y in 0 until EDGE) d[y * EDGE + x] else 0f
            for (y in 0 until EDGE) for (x in 0 until EDGE) if (d[y * EDGE + x] > 0)
                d[y * EDGE + x] = min(min(at(x - 1, y), at(x, y - 1)) + 1, min(at(x - 1, y - 1), at(x + 1, y - 1)) + 1.414f)
            for (y in EDGE - 1 downTo 0) for (x in EDGE - 1 downTo 0) if (d[y * EDGE + x] > 0)
                d[y * EDGE + x] = min(d[y * EDGE + x], min(min(at(x + 1, y), at(x, y + 1)) + 1, min(at(x + 1, y + 1), at(x - 1, y + 1)) + 1.414f))
            return d
        }

        /** Grey and opacity, a byte each: Windows takes it, and it is the smallest that it takes for this. */
        private fun png(wide: Int, high: Int, rows: ByteArray): ByteArray {
            val out = ByteArrayOutputStream()
            fun int(v: Int) = byteArrayOf((v ushr 24).toByte(), (v ushr 16).toByte(), (v ushr 8).toByte(), v.toByte())
            fun part(name: String, data: ByteArray) {
                val all = name.toByteArray() + data
                out.write(int(data.size))
                out.write(all)
                out.write(int(CRC32().apply { update(all) }.value.toInt()))
            }
            fun packed(of: ByteArray): ByteArray {
                val d = Deflater(9)
                d.setInput(of)
                d.finish()
                val to = ByteArrayOutputStream()
                val piece = ByteArray(8192)
                while (!d.finished()) to.write(piece, 0, d.deflate(piece))
                d.end()
                return to.toByteArray()
            }
            // Each line as it is, or as what differs from the one above.
            val line = 1 + 2 * wide
            val up = ByteArray(rows.size) { if (it % line == 0) 2 else if (it < line) rows[it] else (rows[it] - rows[it - line]).toByte() }
            out.write(byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte(), 13, 10, 26, 10))
            part("IHDR", int(wide) + int(high) + byteArrayOf(8, 4, 0, 0, 0))
            part("IDAT", listOf(packed(rows), packed(up)).minBy { it.size })
            part("IEND", ByteArray(0))
            return out.toByteArray()
        }
    }

    /** A colour that is the same everywhere or changes evenly from one side to the other; [misses]: how far the picture is from it. */
    private class Plane(private val c: Array<FloatArray>, val misses: Float) {
        private fun value(k: Int, i: Int) = c[k][0] + c[k][1] * (i % EDGE - EDGE / 2f) / EDGE + c[k][2] * (i / EDGE - EDGE / 2f) / EDGE

        fun distance(i: Int, colour: Int): Float {
            var sum = 0f
            for (k in 0..2) (value(k, i) - (colour shr 16 - 8 * k and 255) / 255f).let { sum += it * it }
            return sqrt(sum / 3)
        }

        val middle = (0..2).fold(0) { all, k -> all shl 8 or (value(k, EDGE * EDGE / 2 + EDGE / 2).coerceIn(0f, 1f) * 255).toInt() }

        companion object {
            /** The best one for those places. What is far from it is left out the second time: the sign may reach the plate's edge. */
            fun of(icon: IntArray, where: (Int) -> Boolean): Plane? {
                val all = icon.indices.filter { it % 3 == it / EDGE % 3 && icon[it] ushr 24 > 200 && where(it) }
                if (all.size < 50) return null
                // One that leads on from the median, not from the mean.
                val median = Array(3) { k -> floatArrayOf(all.map { (icon[it] shr 16 - 8 * k and 255) / 255f }.sorted()[all.size / 2], 0f, 0f) }
                var best = Plane(median, 0f)
                var within = all
                for (near in floatArrayOf(0.25f, 0.12f)) {
                    within = all.filter { best.distance(it, icon[it]) < near }
                    if (within.size < all.size * 6 / 10) return Plane(best.c, 1f)
                    best = Plane(Array(3) { k -> fit(within) { (icon[it] shr 16 - 8 * k and 255) / 255f } }, 0f)
                }
                val off = within.sumOf { best.distance(it, icon[it]).toDouble() } / within.size
                return Plane(best.c, (off + 0.1 * (all.size - within.size) / all.size).toFloat())
            }

            /** The least squares of a + b x + c y. */
            private fun fit(places: List<Int>, value: (Int) -> Float): FloatArray {
                val m = Array(3) { DoubleArray(4) }
                for (i in places) {
                    val row = doubleArrayOf(1.0, (i % EDGE - EDGE / 2.0) / EDGE, (i / EDGE - EDGE / 2.0) / EDGE, value(i).toDouble())
                    for (a in 0..2) for (b in 0..3) m[a][b] += row[a] * row[b]
                }
                for (a in 0..2) {
                    val p = (a..2).maxBy { abs(m[it][a]) }
                    if (abs(m[p][a]) < 1e-9) return floatArrayOf((m[0][3] / m[0][0]).toFloat(), 0f, 0f)
                    m[a] = m[p].also { m[p] = m[a] }
                    for (b in 0..2) if (b != a) (m[b][a] / m[a][a]).let { f -> for (k in a..3) m[b][k] -= f * m[a][k] }
                }
                return FloatArray(3) { (m[it][3] / m[it][it]).toFloat() }
            }
        }
    }
}
