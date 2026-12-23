package com.inkmate.handoff.pdf

import com.inkmate.handoff.model.AnnotationRegion

/**
 * Pure PDF page math shared by the lazy renderer and its JVM tests. Sizes
 * convert from PDF points to millimeters exactly like the desktop worker
 * (`pdf_worker.py` reports points; `pdfdocument.cpp` scales by 25.4/72).
 */
data class PdfPageGeometry(
    val widthPoints: Double,
    val heightPoints: Double,
) {
    init {
        require(widthPoints > 0 && heightPoints > 0) { "PDF page geometry must be positive" }
    }

    val widthMillimeters: Double get() = pointsToMillimeters(widthPoints)
    val heightMillimeters: Double get() = pointsToMillimeters(heightPoints)

    /** Bitmap pixel size at a render scale, at least 1 px per side. */
    fun pixelSize(scale: Float): PixelSize {
        val width = (widthPoints * scale).toInt().coerceAtLeast(1)
        val height = (heightPoints * scale).toInt().coerceAtLeast(1)
        return PixelSize(width, height)
    }

    companion object {
        fun pointsToMillimeters(points: Double): Double = points * 25.4 / 72.0
    }
}

data class PixelSize(val width: Int, val height: Int)

/**
 * Render-scale caps mirroring the desktop worker (`pdf_worker.py`): never
 * above 2x, never wider than 2048 px on the long edge, never more than
 * ~4 megapixels per page.
 */
object RenderScaleMath {
    const val MAX_SCALE = 2.0
    const val MAX_DIMENSION_PX = 2048.0
    const val MAX_PIXELS = 4_000_000.0

    fun cappedScale(requested: Float, geometry: PdfPageGeometry): Float {
        if (requested <= 0f) return 0f
        val area = geometry.widthPoints * geometry.heightPoints
        val byDimension = MAX_DIMENSION_PX / maxOf(geometry.widthPoints, geometry.heightPoints)
        val byArea = if (area > 0) kotlin.math.sqrt(MAX_PIXELS / area) else MAX_SCALE
        return minOf(requested.toDouble(), MAX_SCALE, byDimension, byArea).toFloat()
    }
}

/** Bitmap compression format for lasso region crops. */
enum class RegionImageFormat { JPEG, PNG }

/**
 * Normalized-region crop math ported from `Paper::regionImage`: pad the
 * region by [MARGIN] on each side, map to pixels, clip to the bitmap.
 */
object RegionCropMath {
    const val MARGIN = 0.015

    /**
     * Returns the pixel crop rectangle for [region] over a bitmap of
     * [bitmapWidth] x [bitmapHeight], or null when the region is invalid or
     * its padded crop falls entirely outside the bitmap.
     */
    fun cropRect(
        region: AnnotationRegion,
        bitmapWidth: Int,
        bitmapHeight: Int,
    ): CropRect? {
        if (!region.isValid || bitmapWidth <= 0 || bitmapHeight <= 0) return null
        val x = region.x - MARGIN
        val y = region.y - MARGIN
        val w = region.width + 2 * MARGIN
        val h = region.height + 2 * MARGIN
        val left = (x * bitmapWidth).toInt()
        val top = (y * bitmapHeight).toInt()
        val right = ((x + w) * bitmapWidth).toInt()
        val bottom = ((y + h) * bitmapHeight).toInt()
        val clippedLeft = left.coerceIn(0, bitmapWidth)
        val clippedTop = top.coerceIn(0, bitmapHeight)
        val clippedRight = right.coerceIn(0, bitmapWidth)
        val clippedBottom = bottom.coerceIn(0, bitmapHeight)
        if (clippedRight <= clippedLeft || clippedBottom <= clippedTop) return null
        return CropRect(clippedLeft, clippedTop, clippedRight - clippedLeft, clippedBottom - clippedTop)
    }
}

data class CropRect(val left: Int, val top: Int, val width: Int, val height: Int)
