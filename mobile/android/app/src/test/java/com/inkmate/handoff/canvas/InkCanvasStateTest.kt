package com.inkmate.handoff.canvas

import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Tool
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Stroke buffering, id allocation, undo/redo and render order. */
class InkCanvasStateTest {

    private fun drawStroke(
        state: InkCanvasState,
        viewport: PageViewport,
        from: Pair<Double, Double>,
        to: Pair<Double, Double>,
        tool: Tool = Tool.PEN,
    ) {
        state.press(viewport, from.first, from.second, tool, BrushAppearance(), eraser = false)
        state.drag(viewport, to.first, to.second, timeMs = 1L, pressure = null, tiltX = 0.0, tiltY = 0.0, buttons = 0)
        state.release(viewport)
    }

    @Test
    fun allocatesMonotoneStrokeIdsFromOne() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        drawStroke(state, viewport, 300.0 to 400.0, 400.0 to 500.0)
        assertEquals(listOf(1, 2), state.strokes.map { it.id })
    }

    @Test
    fun resumesIdAllocationAboveLoadedStrokes() {
        val state = InkCanvasState(
            initialStrokes = listOf(
                CanvasFixtures.stroke(5, points = *arrayOf(0.1 to 0.1, 0.2 to 0.2)),
                CanvasFixtures.stroke(9, points = *arrayOf(0.3 to 0.3, 0.4 to 0.4)),
            ),
        )
        val viewport = CanvasFixtures.viewport()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        assertEquals(listOf(5, 9, 10), state.strokes.map { it.id })
    }

    @Test
    fun storesNormalizedClampedSamples() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        state.press(viewport, 100.0, 200.0, Tool.PEN, BrushAppearance(), eraser = false)
        // Drag far outside the page: the sample clamps into [0,1].
        state.drag(viewport, 5000.0, -100.0, 5L, 0.8, 3.0, 4.0, 1)
        state.release(viewport)
        val stroke = state.strokes.single()
        // Anchor at press, one move, closing sample at release.
        assertEquals(3, stroke.samples.size)
        val last = stroke.samples.last()
        assertEquals(1.0, last.x, 1e-9)
        assertEquals(0.0, last.y, 1e-9)
        assertEquals(0.8, stroke.samples[1].pressure!!, 1e-9)
        assertEquals(1, stroke.samples[1].buttons)
    }

    @Test
    fun undoAndRedoSwapWholeStrokeLists() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        drawStroke(state, viewport, 300.0 to 400.0, 400.0 to 500.0)
        assertTrue(state.canUndo)
        assertFalse(state.canRedo)
        state.undo()
        assertEquals(1, state.strokes.size)
        assertTrue(state.canRedo)
        state.redo()
        assertEquals(2, state.strokes.size)
        state.undo()
        state.undo()
        assertEquals(0, state.strokes.size)
        assertFalse(state.canUndo)
    }

    @Test
    fun undoHistoryIsCappedAtForty() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        repeat(45) { index ->
            drawStroke(state, viewport, (index * 10.0) to 200.0, (index * 10.0 + 5.0) to 300.0)
        }
        assertEquals(45, state.strokes.size)
        var undoCount = 0
        while (state.canUndo) {
            state.undo()
            undoCount++
        }
        assertEquals(InkCanvasState.UNDO_LIMIT, undoCount)
        assertEquals(45 - InkCanvasState.UNDO_LIMIT, state.strokes.size)
    }

    @Test
    fun undoRedoAreIgnoredDuringAGesture() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        state.press(viewport, 300.0, 400.0, Tool.PEN, BrushAppearance(), eraser = false)
        state.drag(viewport, 350.0, 450.0, 1L, null, 0.0, 0.0, 0)
        state.undo()
        assertEquals(2, state.strokes.size) // untouched mid-gesture
        state.release(viewport)
        state.undo()
        assertEquals(1, state.strokes.size)
    }

    @Test
    fun undoClearsTheSelection() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        lasso(state, viewport, listOf(50.0 to 150.0, 250.0 to 150.0, 250.0 to 350.0, 50.0 to 350.0))
        assertEquals(1, state.selection.size)
        state.undo()
        assertTrue(state.selection.isEmpty())
        assertNull(state.selectedRegion)
    }

    /** Runs a lasso gesture along [points] and releases. */
    private fun lasso(state: InkCanvasState, viewport: PageViewport, points: List<Pair<Double, Double>>) {
        state.press(viewport, points.first().first, points.first().second, Tool.LASSO, BrushAppearance(), eraser = false)
        for (point in points.drop(1)) {
            state.drag(viewport, point.first, point.second, 1L, null, 0.0, 0.0, 0)
        }
        state.release(viewport)
    }

    @Test
    fun pressReleaseWithoutMovementKeepsASingleDotStroke() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        state.press(viewport, 100.0, 200.0, Tool.PEN, BrushAppearance(), eraser = false)
        state.release(viewport)
        val dot = state.strokes.single()
        assertEquals(2, dot.samples.size) // anchor at press + closing sample
        assertEquals(0.1, dot.samples[0].x, 1e-9)
        assertEquals((200.0 - viewport.inkArea.top) / viewport.inkArea.height, dot.samples[0].y, 1e-9)
    }

    @Test
    fun cancelGestureRevertsAPartialStroke() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        state.press(viewport, 300.0, 400.0, Tool.PEN, BrushAppearance(), eraser = false)
        state.drag(viewport, 400.0, 400.0, 1L, null, 0.0, 0.0, 0)
        state.cancelGesture()
        assertEquals(1, state.strokes.size)
        assertFalse(state.isGestureActive)
    }

    @Test
    fun pressOutsideThePageIsRejected() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        assertFalse(state.press(viewport, 500.0, 50.0, Tool.PEN, BrushAppearance(), eraser = false))
        assertFalse(state.isGestureActive)
        assertTrue(state.strokes.isEmpty())
    }

    @Test
    fun markerStrokesRenderUnderPenStrokes() {
        val state = InkCanvasState(
            initialStrokes = listOf(
                CanvasFixtures.stroke(1, tool = Tool.PEN, points = *arrayOf(0.1 to 0.1, 0.2 to 0.2)),
                CanvasFixtures.stroke(2, tool = Tool.MARKER, points = *arrayOf(0.3 to 0.3, 0.4 to 0.4)),
                CanvasFixtures.stroke(3, tool = Tool.PEN, points = *arrayOf(0.5 to 0.5, 0.6 to 0.6)),
                CanvasFixtures.stroke(4, tool = Tool.MARKER, points = *arrayOf(0.7 to 0.7, 0.8 to 0.8)),
            ),
        )
        assertEquals(
            listOf(Tool.MARKER, Tool.MARKER, Tool.PEN, Tool.PEN),
            state.orderedForRendering().map { it.tool },
        )
        // Stable inside each group.
        assertEquals(listOf(2, 4, 1, 3), state.orderedForRendering().map { it.id })
    }

    @Test
    fun onChangedFiresForEveryMutation() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        var changes = 0
        state.onChanged = { changes++ }
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        assertTrue(changes >= 3) // press + drag + release
        val before = changes
        state.undo()
        assertTrue(changes > before)
    }

    @Test
    fun revisionIncreasesMonotonically() {
        val viewport = CanvasFixtures.viewport()
        val state = InkCanvasState()
        val revisions = mutableListOf<Int>()
        state.onChanged = { revisions.add(state.revision) }
        drawStroke(state, viewport, 100.0 to 200.0, 200.0 to 300.0)
        assertEquals(revisions, revisions.sorted())
        assertTrue(revisions.last() >= 3)
    }
}
