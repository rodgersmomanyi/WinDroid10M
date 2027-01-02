package run.w10m.app

import android.content.pm.LauncherActivityInfo
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.drawable.AdaptiveIconDrawable
import android.graphics.drawable.Drawable
import android.os.Build
import java.io.ByteArrayOutputStream

/** The pictures of an app for Windows: [small] for its list and small tiles, [tile] for square ones, [wide] for wide ones; and what is behind them. */
class AppIcon(val small: Picture, val tile: Picture, val wide: Picture, val plate: Int?) {
    class Picture(val bytes: ByteArray, val ends: String)

    companion object {
        /** Pictures made otherwise than before: each app gets its own anew. */
        const val VERSION = 1

        /** The small one is shown with 32 to 71 of Windows' units, the other with 150: so large that a phone's screen has enough of them. */
        private const val SMALL = 176
        private const val TILE = 300

        /** A wide tile is as high as a square one, and 310 to 150 of Windows' units. Its sign is as large as in that. */
        private const val WIDE = 620

        /** So much of the plate Windows' own apps fill with their signs. */
        private const val IN_SMALL = 0.66f
        private const val IN_TILE = 0.42f

        /** So much of an adaptive icon's layer is to be seen; the rest is there to be moved. */
        private const val LAYER = 108
        private const val SEEN = 72

        fun of(app: LauncherActivityInfo) = of(app.getIcon(640))

        fun of(icon: Drawable): AppIcon {
            val layers = icon as? AdaptiveIconDrawable
            val single = if (Build.VERSION.SDK_INT >= 33) layers?.monochrome else null
            val fore = layers?.foreground?.let(::layer)
            val ground = layers?.background?.let(::layer) ?: IntArray(Sign.EDGE * Sign.EDGE) { -1 }
            val sign = if (fore == null) Sign.whole(draw(icon, 0, Sign.EDGE)) else Sign.layered(fore, ground)
            val best = single?.let { Sign.single(layer(it)) } ?: sign
            if (best != null) return AppIcon(Picture(best.png(SMALL, IN_SMALL), ".png"), Picture(best.png(TILE, IN_TILE), ".png"),
                Picture(best.png(TILE, IN_TILE, WIDE), ".png"), sign?.plate ?: best.plate)
            // A photograph, or a drawing without a sign in it: the picture itself, to the edges of the plate, as games have it in Windows.
            return Picture(photo(icon, layers != null, TILE), ".jpg").let { AppIcon(it, it, Picture(photo(icon, layers != null, WIDE), ".jpg"), null) }
        }

        /** As Android's launcher shows it. */
        fun asItIs(icon: Drawable, size: Int) = bitmap(icon, 0, size)

        private fun layer(what: Drawable) = draw(what, Sign.EDGE * (LAYER - SEEN) / SEEN / 2, Sign.EDGE)

        /** The middle of it, [size] wide, without [around] at each side. */
        private fun bitmap(what: Drawable, around: Int, size: Int): Bitmap {
            val to = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
            // The same drawable may be in use elsewhere, with other bounds.
            val d = what.constantState?.newDrawable()?.mutate() ?: what
            d.setBounds(-around, -around, size + around, size + around)
            d.draw(Canvas(to))
            return to
        }

        private fun draw(what: Drawable, around: Int, size: Int): IntArray {
            val b = bitmap(what, around, size)
            return IntArray(size * size).also { b.getPixels(it, 0, size, 0, 0, size, size) }.also { b.recycle() }
        }

        /** [wide]: the picture is in the middle, and at its sides is what is behind it. */
        private fun photo(icon: Drawable, layered: Boolean, wide: Int): ByteArray {
            val all = Bitmap.createBitmap(wide, TILE, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(all)
            val left = (wide - TILE) / 2f
            if (layered) {
                icon as AdaptiveIconDrawable
                val around = TILE * (LAYER - SEEN) / SEEN / 2
                // The ground reaches as far as the tile does: it is a colour, or something without a middle.
                icon.background?.let { canvas.drawBitmap(bitmap(it, around * wide / TILE, wide), 0f, (TILE - wide) / 2f, null) }
                icon.foreground?.let { canvas.drawBitmap(bitmap(it, around, TILE), left, 0f, null) }
            } else {
                // Round corners are cut off; what else it leaves free gets the colour that it has at its rim.
                val (colour, full) = Sign.rim(draw(icon, 0, Sign.EDGE))
                canvas.drawColor(colour)
                canvas.drawBitmap(bitmap(icon, if (full > 0.85f) TILE / 12 else 0, TILE), left, 0f, null)
            }
            return ByteArrayOutputStream().also { all.compress(Bitmap.CompressFormat.JPEG, 85, it) }.toByteArray()
        }
    }
}
