package com.inkmate.handoff.canvas

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Letterbox/pan/zoom math parity with the desktop `Paper::inkArea`. */
class PageViewportTest {

    private fun viewport(): PageViewport = PageViewport(
        viewWidth = 1000.0,
        viewHeight = 1000.0,
        pageWidthMm = 297.0,
        pageHeightMm = 210.0,
    )

    @Test
    fun letterboxesThePageWithKeepAspectRatio() {
        val ink = viewport().inkArea
        assertEquals(0.0, ink.left, 1e-9)
        assertEquals(1000.0, ink.width, 1e-9)
        // 1000 - 210*1000/297 = 292.929... tall letterbox split in half.
        assertEquals((1000.0 - 210_000.0 / 297) / 2, ink.top, 1e-9)
        assertEquals(210_000.0 / 297, ink.height, 1e-9)
    }

    @Test
    fun pageToViewMatchesDesktopToWidget() {
        val viewport = viewport()
        val center = viewport.pageToView(0.5, 0.5)
        assertEquals(500.0, center.x, 1e-9)
        assertEquals(viewport.inkArea.top + 0.5 * viewport.inkArea.height, center.y, 1e-9)
    }

    @Test
    fun viewToPageRoundTripsAndClamps() {
        val viewport = viewport()
        val page = viewport.viewToPageClamped(
            500.0,
            viewport.inkArea.top + 0.5 * viewport.inkArea.height,
        )
        assertEquals(0.5, page.x, 1e-9)
        assertEquals(0.5, page.y, 1e-9)
        val clamped = viewport.viewToPageClamped(-500.0, 5000.0)
        assertEquals(0.0, clamped.x, 1e-9)
        assertEquals(1.0, clamped.y, 1e-9)
    }

    @Test
    fun insidePageMirrorsInkAreaContains() {
        val viewport = viewport()
        assertTrue(viewport.isInsidePage(500.0, 500.0))
        assertTrue(viewport.isInsidePage(0.0, viewport.inkArea.top))
        assertFalse(viewport.isInsidePage(500.0, 100.0))
        assertFalse(viewport.isInsidePage(1001.0, 500.0))
    }

    @Test
    fun zoomClampsToDesktopLimits() {
        assertEquals(4.0, viewport().zoomBy(10.0, PointD(500.0, 500.0)).zoom, 1e-9)
        assertEquals(0.25, viewport().zoomBy(0.01, PointD(500.0, 500.0)).zoom, 1e-9)
    }

    @Test
    fun zoomKeepsTheFocusPagePointFixed() {
        val zoomed = viewport().zoomBy(2.0, PointD(500.0, 500.0))
        assertEquals(2.0, zoomed.zoom, 1e-9)
        val ink = zoomed.inkArea
        assertEquals(2000.0, ink.width, 1e-9)
        assertEquals(-500.0, ink.left, 1e-9)
        // The page point under the focus pixel before zoom stays there.
        val anchor = zoomed.pageToView(0.5, 0.5)
        assertEquals(500.0, anchor.x, 1e-9)
        assertEquals(500.0, anchor.y, 1e-9)
    }

    @Test
    fun panShiftsTheInkAreaAndFitPageResets() {
        val panned = viewport().panBy(50.0, -20.0)
        assertEquals(50.0, panned.inkArea.left, 1e-9)
        assertEquals(viewport().inkArea.top - 20.0, panned.inkArea.top, 1e-9)
        val reset = panned.zoomBy(2.0, PointD(500.0, 500.0)).fitPage()
        assertEquals(PageViewport.DEFAULT_ZOOM, reset.zoom, 1e-9)
        assertEquals(0.0, reset.panX, 1e-9)
        assertEquals(0.0, reset.panY, 1e-9)
    }

    @Test
    fun degenerateViewsStaySafe() {
        val empty = PageViewport(0.0, 0.0, 297.0, 210.0)
        assertEquals(0.0, empty.fitScale, 1e-9)
        assertEquals(0.0, empty.inkArea.width, 1e-9)
        assertEquals(0.0, empty.viewToPageClamped(10.0, 10.0).x, 1e-9)
    }
}
