package com.inkmate.handoff.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.util.Base64
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import java.io.ByteArrayOutputStream

/**
 * Renders fixed-resolution page/crop images for tutor requests, porting the
 * desktop `payload()` image pipeline in `prototype/desktop/tutor.cpp`: the
 * whole page renders at a fixed resolution independent of the current zoom
 * (desktop 1600 px then downscaled to 900; here directly ~900 px wide), the
 * crop region pads by 1.5 % on each side exactly like `Paper::regionImage`,
 * and both images travel as PNG base64.
 *
 * Strokes draw with the same union-of-quads/discs algorithm as the on-screen
 * `InkCanvas` renderer so uploaded ink matches what the learner sees.
 */
object PageImageRenderer {

    private const val TARGET_WIDTH_PX = 900
    private const val PAPER_COLOR = 0xFFFDFDF8.toInt()
    private const val REGION_MARGIN = 0.015

    /** Renders the full page (paper + strokes + optional PDF background) as PNG base64. */
    fun contextImageBase64(
        pageWidthMm: Double,
        pageHeightMm: Double,
        strokes: List<Stroke>,
        background: Bitmap? = null,
    ): String {
        val bitmap = renderPage(pageWidthMm, pageHeightMm, strokes, background) ?: return ""
        return bitmap.toPngBase64().also { bitmap.recycle() }
    }

    /**
     * Crops the padded region of a rendered page as PNG base64; [background]
     * supplies the PDF page so lecture-ink crops include the printed context.
     */
    fun cropImageBase64(
        pageWidthMm: Double,
        pageHeightMm: Double,
        strokes: List<Stroke>,
        region: AnnotationRegion,
        background: Bitmap? = null,
    ): String {
        val page = renderPage(pageWidthMm, pageHeightMm, strokes, background) ?: return ""
        val width = page.width
        val height = page.height
        val x = region.x - REGION_MARGIN
        val y = region.y - REGION_MARGIN
        val w = region.width + 2 * REGION_MARGIN
        val h = region.height + 2 * REGION_MARGIN
        val left = (x * width).toInt().coerceIn(0, width)
        val top = (y * height).toInt().coerceIn(0, height)
        val right = ((x + w) * width).toInt().coerceIn(0, width)
        val bottom = ((y + h) * height).toInt().coerceIn(0, height)
        if (right <= left || bottom <= top) {
            page.recycle()
            return ""
        }
        val crop = Bitmap.createBitmap(page, left, top, right - left, bottom - top)
        val encoded = crop.toPngBase64()
        crop.recycle()
        page.recycle()
        return encoded
    }

    private fun renderPage(
        pageWidthMm: Double,
        pageHeightMm: Double,
        strokes: List<Stroke>,
        background: Bitmap?,
    ): Bitmap? {
        if (pageWidthMm <= 0 || pageHeightMm <= 0) return null
        val aspect = pageHeightMm / pageWidthMm
        val width = TARGET_WIDTH_PX
        val height = (TARGET_WIDTH_PX * aspect).toInt().coerceAtLeast(1)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(PAPER_COLOR)
        if (background != null) {
            val paint = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
            canvas.drawBitmap(background, null, android.graphics.Rect(0, 0, width, height), paint)
        }
        val painter = StrokePainter(width, height)
        // Markers render under pen strokes, matching the canvas and desktop export.
        for (stroke in strokes.sortedBy { if (it.tool == Tool.MARKER) 0 else 1 }) {
            painter.draw(canvas, stroke)
        }
        return bitmap
    }

    /** Decodes PNG/JPEG bytes into a base64 PNG string; null on decode failure. */
    fun reencodePngBase64(bytes: ByteArray): String? {
        val decoded = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return null
        return decoded.toPngBase64().also { decoded.recycle() }
    }

    private fun Bitmap.toPngBase64(): String {
        val output = ByteArrayOutputStream()
        compress(Bitmap.CompressFormat.PNG, 100, output)
        return Base64.encodeToString(output.toByteArray(), Base64.NO_WRAP)
    }
}

/**
 * Screen-scale port of `Paper::paintStrokeInArea` (shared shape with the
 * `InkCanvas` renderer): pressure-sensitive strokes fill the union of
 * per-segment quads and per-sample discs, plain strokes draw a round-cap
 * centerline, single samples draw a disc. Samples are normalized to the
 * writable page in [0,1], so [pageWidthPx]/[pageHeightPx] are the bitmap
 * dimensions of the rendered page.
 */
internal class StrokePainter(private val pageWidthPx: Int, private val pageHeightPx: Int) {

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)

    fun draw(canvas: Canvas, stroke: Stroke) {
        if (stroke.samples.isEmpty()) return
        val brush = stroke.brush
        val argb = try {
            Color.parseColor(brush.color)
        } catch (_: IllegalArgumentException) {
            return
        }
        val opacity = if (stroke.tool == Tool.MARKER) 0.43 else 1.0
        val alpha = ((argb ushr 24) and 0xFF) * opacity
        paint.color = (alpha.toInt().coerceIn(0, 255) shl 24) or (argb and 0xFFFFFF)

        val centers = FloatArray(stroke.samples.size * 2)
        val radii = FloatArray(stroke.samples.size)
        for ((index, sample) in stroke.samples.withIndex()) {
            centers[index * 2] = (sample.x * pageWidthPx).toFloat()
            centers[index * 2 + 1] = (sample.y * pageHeightPx).toFloat()
            val pressure = (sample.pressure ?: 0.45).coerceIn(0.0, 1.0)
            val widthFactor = if (brush.pressureSensitive) 0.35 + 1.3 * pressure else 1.0
            radii[index] = (brush.width * widthFactor / 2).toFloat()
        }

        if (centers.size == 2) {
            val path = Path()
            path.addCircle(centers[0], centers[1], radii[0], Path.Direction.CW)
            paint.style = Paint.Style.FILL
            canvas.drawPath(path, paint)
            return
        }
        if (!brush.pressureSensitive) {
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = brush.width.toFloat()
            paint.strokeCap = Paint.Cap.ROUND
            paint.strokeJoin = Paint.Join.ROUND
            val path = Path()
            path.moveTo(centers[0], centers[1])
            for (i in 1 until radii.size) {
                path.lineTo(centers[i * 2], centers[i * 2 + 1])
            }
            canvas.drawPath(path, paint)
            return
        }
        val path = Path()
        path.fillType = Path.FillType.WINDING
        for (i in 1 until radii.size) {
            val x1 = centers[(i - 1) * 2]
            val y1 = centers[(i - 1) * 2 + 1]
            val x2 = centers[i * 2]
            val y2 = centers[i * 2 + 1]
            val dx = (x2 - x1).toDouble()
            val dy = (y2 - y1).toDouble()
            val length = kotlin.math.hypot(dx, dy)
            if (length == 0.0) continue
            val nx = (-dy / length).toFloat()
            val ny = (dx / length).toFloat()
            path.moveTo(x1 - nx * radii[i - 1], y1 - ny * radii[i - 1])
            path.lineTo(x2 - nx * radii[i], y2 - ny * radii[i])
            path.lineTo(x2 + nx * radii[i], y2 + ny * radii[i])
            path.lineTo(x1 + nx * radii[i - 1], y1 + ny * radii[i - 1])
            path.close()
        }
        for (i in radii.indices) {
            path.addCircle(centers[i * 2], centers[i * 2 + 1], radii[i], Path.Direction.CW)
        }
        paint.style = Paint.Style.FILL
        canvas.drawPath(path, paint)
    }
}
