package com.inkmate.handoff.canvas

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Tool
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.security.MessageDigest

/** Whole-stroke eraser, lasso selection, PDF regions and staleness marking. */
class InkCanvasStateEraserLassoTest {

    private val viewport = CanvasFixtures.viewport()

    private fun newState(vararg strokes: com.inkmate.handoff.model.Stroke) = InkCanvasState(
        initialStrokes = strokes.toList(),
    )

    private fun erase(
        state: InkCanvasState,
        from: Pair<Double, Double>,
        to: Pair<Double, Double>,
    ) {
        state.press(viewport, from.first, from.second, Tool.PEN, BrushAppearance(), eraser = true)
        state.drag(viewport, to.first, to.second, 1L, null, 0.0, 0.0, 0)
        state.release(viewport)
    }

    private fun lasso(state: InkCanvasState, points: List<Pair<Double, Double>>): LassoResult? {
        state.press(
            viewport, points.first().first, points.first().second,
            Tool.LASSO, BrushAppearance(), eraser = false,
        )
        for (point in points.drop(1)) {
            state.drag(viewport, point.first, point.second, 1L, null, 0.0, 0.0, 0)
        }
        return state.release(viewport)
    }

    // ----------------------------------------------------------- eraser

    @Test
    fun eraserRemovesWholeStrokesAlongTheMotion() {
        val state = newState(
            CanvasFixtures.stroke(1, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5)),
            CanvasFixtures.stroke(2, points = *arrayOf(0.2 to 0.1, 0.8 to 0.1)),
        )
        erase(state, 100.0 to 500.0, 900.0 to 500.0)
        assertEquals(listOf(2), state.strokes.map { it.id })
    }

    @Test
    fun oneEraserGestureIsOneUndoStep() {
        val state = newState(
            CanvasFixtures.stroke(1, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5)),
            // Vertical stroke crossing the second erase leg at view x = 500.
            CanvasFixtures.stroke(2, points = *arrayOf(0.5 to 0.55, 0.5 to 0.65)),
        )
        state.press(viewport, 100.0, 500.0, Tool.PEN, BrushAppearance(), eraser = true)
        state.drag(viewport, 900.0, 500.0, 1L, null, 0.0, 0.0, 0)
        state.drag(viewport, 500.0, 570.0, 2L, null, 0.0, 0.0, 0)
        state.release(viewport)
        assertEquals(0, state.strokes.size)
        assertTrue(state.canUndo)
        state.undo()
        assertEquals(2, state.strokes.size)
    }

    @Test
    fun eraserWidthIsThirteenScreenPixels() {
        // 7 view px below the stroke centerline: outside the 13 px eraser.
        val farY = 500.0 + 7.0
        // 5 view px below: within the eraser half-width.
        val nearY = 500.0 + 5.0
        val far = newState(CanvasFixtures.stroke(1, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5)))
        erase(far, 100.0 to farY, 900.0 to farY)
        assertEquals(1, far.strokes.size)

        val near = newState(CanvasFixtures.stroke(1, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5)))
        erase(near, 100.0 to nearY, 900.0 to nearY)
        assertEquals(0, near.strokes.size)
    }

    @Test
    fun singleDotStrokesAreErasable() {
        val state = newState(CanvasFixtures.stroke(1, points = *arrayOf(0.5 to 0.5)))
        erase(state, 100.0 to 500.0, 900.0 to 500.0)
        assertEquals(0, state.strokes.size)
    }

    @Test
    fun eraserWithoutHitsLeavesNoUndoEntry() {
        val state = newState(CanvasFixtures.stroke(1, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5)))
        erase(state, 100.0 to 100.0, 900.0 to 100.0) // nowhere near the stroke
        assertEquals(1, state.strokes.size)
        assertFalse(state.canUndo)
    }

    // ------------------------------------------------------------- lasso

    @Test
    fun lassoSelectsEnclosedAndCrossedStrokes() {
        val state = newState(
            CanvasFixtures.stroke(1, points = *arrayOf(0.3 to 0.5, 0.7 to 0.5)), // fully inside
            CanvasFixtures.stroke(2, points = *arrayOf(0.1 to 0.5, 0.9 to 0.5)), // crosses both sides
            CanvasFixtures.stroke(3, points = *arrayOf(0.3 to 0.9, 0.7 to 0.9)), // outside
        )
        val result = lasso(state, listOf(200.0 to 300.0, 800.0 to 300.0, 800.0 to 700.0, 200.0 to 700.0))
        assertEquals(listOf(1, 2), result?.selectedStrokeIds)
        assertEquals(listOf(1, 2), state.selection)
        assertNull(result?.region)
        assertEquals("", result?.regionHash)
    }

    @Test
    fun lassoMissSelectsNothingWithoutPdf() {
        val state = newState(CanvasFixtures.stroke(1, points = *arrayOf(0.3 to 0.5, 0.7 to 0.5)))
        val result = lasso(state, listOf(10.0 to 10.0, 60.0 to 10.0, 60.0 to 60.0, 10.0 to 60.0))
        assertTrue(result?.selectedStrokeIds.isNullOrEmpty())
        assertNull(result?.region)
    }

    @Test
    fun lassoOverPdfWithoutInkFallsBackToARegion() {
        val state = InkCanvasState(
            initialStrokes = emptyList(),
            sourcePdfPage = 3,
            hasPdfBackground = true,
        )
        val result = lasso(state, listOf(200.0 to 300.0, 800.0 to 300.0, 800.0 to 700.0, 200.0 to 700.0))
        val region = result?.region
        assertTrue(region != null && region.isValid)
        assertEquals(0.2, region!!.x, 1e-9)
        assertEquals(0.6, region.width, 1e-9)
        // (300 - inkTop) / inkHeight with inkTop = 14500/99, inkHeight = 70000/99.
        assertEquals(15200.0 / 70000.0, region.y, 1e-9)
        assertEquals(39600.0 / 70000.0, region.height, 1e-9)
        // Independent hash over the desktop canonical spec string.
        val expected = sha256Hex("[\"pdf-region\",3,2000,2171,6000,5657]")
        assertEquals(expected, result!!.regionHash)
        assertEquals(state.selectedRegion, region)
    }

    @Test
    fun tinyRegionsAreRejected() {
        val state = InkCanvasState(sourcePdfPage = 0, hasPdfBackground = true)
        val result = lasso(state, listOf(100.0 to 100.0, 110.0 to 100.0, 110.0 to 110.0, 100.0 to 110.0))
        assertNull(result?.region)
        assertTrue(state.selectedRegion == null)
    }

    @Test
    fun regionsClipToThePageArea() {
        val state = InkCanvasState(sourcePdfPage = 0, hasPdfBackground = true)
        // Lasso presses must start on the page; the wide box still reaches
        // beyond the letterbox so the region clips to [0,1].
        val result = lasso(
            state,
            listOf(10.0 to 200.0, 990.0 to 200.0, 990.0 to 800.0, 10.0 to 800.0),
        )
        val region = result?.region
        assertTrue(region != null && region.isValid)
        assertTrue(region!!.x >= 0.0 && region.y >= 0.0)
        assertTrue(region.x + region.width <= 1.0 + 1e-9)
        assertTrue(region.y + region.height <= 1.0 + 1e-9)
    }

    @Test
    fun regionHashDelegatesToTheSharedModelFunction() {
        // The model hashes whatever page index it is given; pages without a
        // PDF source simply hash over -1 (the desktop behavior).
        val plainState = InkCanvasState()
        val pdfState = InkCanvasState(sourcePdfPage = 7)
        val region = com.inkmate.handoff.model.AnnotationRegion(0.1, 0.1, 0.2, 0.2)
        assertEquals(
            com.inkmate.handoff.model.Annotation.regionHash(-1, region),
            plainState.regionHash(region),
        )
        assertEquals(
            com.inkmate.handoff.model.Annotation.regionHash(7, region),
            pdfState.regionHash(region),
        )
        assertNotEquals(plainState.regionHash(region), pdfState.regionHash(region))
        assertNotEquals("", pdfState.regionHash(region))
    }

    // --------------------------------------------------------- staleness

    @Test
    fun erasingReferencedStrokesMarksAnnotationsStale() {
        val state = InkCanvasState(
            initialStrokes = listOf(CanvasFixtures.stroke(7, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5))),
            initialAnnotations = listOf(CanvasFixtures.annotation(listOf(7))),
        )
        assertFalse(state.annotations.single().stale)
        erase(state, 100.0 to 500.0, 900.0 to 500.0)
        assertTrue(state.annotations.single().stale)
    }

    @Test
    fun stalenessSurvivesUndo() {
        val state = InkCanvasState(
            initialStrokes = listOf(CanvasFixtures.stroke(7, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5))),
            initialAnnotations = listOf(CanvasFixtures.annotation(listOf(7))),
        )
        erase(state, 100.0 to 500.0, 900.0 to 500.0)
        state.undo()
        assertEquals(1, state.strokes.size)
        assertTrue(state.annotations.single().stale)
    }

    @Test
    fun regionOnlyAnnotationsNeverGoStale() {
        val state = InkCanvasState(
            initialStrokes = listOf(CanvasFixtures.stroke(7, points = *arrayOf(0.2 to 0.5, 0.8 to 0.5))),
            initialAnnotations = listOf(
                Annotation(
                    anchorId = "00000000-0000-0000-0000-000000000002",
                    pageId = "page-1",
                    strokeIds = emptyList(),
                    anchorHash = "0".repeat(64),
                    region = com.inkmate.handoff.model.AnnotationRegion(0.1, 0.1, 0.2, 0.2),
                ),
            ),
        )
        erase(state, 100.0 to 500.0, 900.0 to 500.0)
        assertFalse(state.annotations.single().stale)
    }

    private fun sha256Hex(value: String): String =
        MessageDigest.getInstance("SHA-256")
            .digest(value.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
}
