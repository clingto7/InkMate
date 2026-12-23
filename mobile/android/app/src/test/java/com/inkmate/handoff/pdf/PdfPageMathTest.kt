package com.inkmate.handoff.pdf

import com.inkmate.handoff.model.AnnotationRegion
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Geometry, mm conversion, render-scale caps and region crop math. */
class PdfPageMathTest {

    @Test
    fun convertsPointsToMillimetersLikeTheDesktop() {
        assertEquals(612.0 * 25.4 / 72.0, PdfPageGeometry.pointsToMillimeters(612.0), 1e-9)
        val geometry = PdfPageGeometry(612.0, 792.0)
        assertEquals(215.9, geometry.widthMillimeters, 1e-9)
        assertEquals(279.4, geometry.heightMillimeters, 1e-9)
    }

    @Test
    fun pixelSizeScalesAndNeverCollapses() {
        val size = PdfPageGeometry(595.0, 842.0).pixelSize(2f)
        assertEquals(1190, size.width)
        assertEquals(1684, size.height)
        val tiny = PdfPageGeometry(0.5, 0.5).pixelSize(0.1f)
        assertEquals(1, tiny.width)
        assertEquals(1, tiny.height)
    }

    @Test
    fun renderScaleFollowsTheDesktopWorkerCaps() {
        val letter = PdfPageGeometry(612.0, 792.0)
        assertEquals(2.0f, RenderScaleMath.cappedScale(4f, letter), 1e-6f)
        assertEquals(1.5f, RenderScaleMath.cappedScale(1.5f, letter), 1e-6f)
        // Huge page: the 2048 px long-edge cap wins (float-precision delta).
        val huge = PdfPageGeometry(3000.0, 4000.0)
        assertEquals(2048.0 / 4000.0, RenderScaleMath.cappedScale(4f, huge).toDouble(), 1e-6)
        // Dense small page: the area and dimension caps sit above the 2x
        // ceiling, so MAX_SCALE still wins.
        val dense = PdfPageGeometry(100.0, 100.0)
        assertEquals(2.0f, RenderScaleMath.cappedScale(4f, dense), 1e-6f)
        assertEquals(0f, RenderScaleMath.cappedScale(0f, letter), 1e-9f)
    }

    @Test
    fun cropRectPadsByOnePointFivePercent() {
        val region = AnnotationRegion(0.5, 0.5, 0.2, 0.2)
        val crop = RegionCropMath.cropRect(region, 1000, 1000)!!
        assertEquals(485, crop.left)
        assertEquals(485, crop.top)
        assertEquals(230, crop.width)
        assertEquals(230, crop.height)
    }

    @Test
    fun cropRectClipsToTheBitmap() {
        val crop = RegionCropMath.cropRect(AnnotationRegion(0.0, 0.0, 0.01, 0.01), 1000, 1000)!!
        assertEquals(0, crop.left)
        assertEquals(0, crop.top)
        assertEquals(25, crop.width)
        assertEquals(25, crop.height)
        assertNull(RegionCropMath.cropRect(AnnotationRegion(1.5, 0.0, 0.2, 0.2), 1000, 1000))
    }

    @Test
    fun cropRectRejectsInvalidRegionsAndBitmaps() {
        assertNull(RegionCropMath.cropRect(AnnotationRegion(0.1, 0.1, 0.0, 0.2), 1000, 1000))
        assertNull(RegionCropMath.cropRect(AnnotationRegion(0.1, 0.1, 0.2, 0.2), 0, 1000))
    }

    @Test
    fun pageGeometryRejectsNonPositiveSizes() {
        assertFalse(runCatching { PdfPageGeometry(0.0, 10.0) }.isSuccess)
    }
}
