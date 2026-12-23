package com.inkmate.handoff.canvas

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool

/**
 * Framework-free editor state for one notebook page, ported from the desktop
 * `Paper` class (`prototype/desktop/paper.cpp`):
 *
 * - strokes live on the page with normalized [0,1] sample coordinates and
 *   monotonically increasing ids starting at 1 (`nextId`);
 * - undo/redo snapshot whole stroke lists, capped at 40 entries (`remember`);
 * - the eraser removes whole strokes intersected by the eraser motion path
 *   (13 px wide on screen, `eraseBetween`);
 * - the lasso selects strokes whose outline meets the closed polygon and,
 *   on PDF-backed pages with no ink hit, falls back to a rectangle region
 *   at least 12 px on each side (`apply`/TabletRelease);
 * - annotations whose referenced strokes were erased are marked stale so a
 *   discussion never becomes unreadable (`Notebook::fromJson` rule, applied
 *   monotonically at edit time);
 * - rendering order puts translucent marker strokes under pen strokes.
 *
 * All pixel-sensitive thresholds (eraser width, minimum region size) are
 * expressed in view pixels, so callers pass the current [PageViewport].
 * The class performs no drawing itself; `InkCanvas.kt` renders from it.
 */
class InkCanvasState(
    initialStrokes: List<Stroke> = emptyList(),
    initialAnnotations: List<Annotation> = emptyList(),
    val sourcePdfPage: Int = -1,
    private val hasPdfBackground: Boolean = false,
) {
    companion object {
        /** `Paper::remember` keeps at most 40 undo snapshots. */
        const val UNDO_LIMIT = 40

        /** `Paper::eraseBetween` strokes a 13 px wide eraser path. */
        const val ERASER_WIDTH_PX = 13.0

        /** Desktop release handling accepts regions of at least 12x12 px. */
        const val MIN_REGION_PX = 12.0

        /** `Sample.pressure` fallback when a device reports none. */
        const val DEFAULT_PRESSURE = 0.45

        /** `Paper::paintStrokeInArea` marker opacity. */
        const val MARKER_OPACITY = 0.43
    }

    /** Monotone change counter; UI layers observe it to redraw cheaply. */
    var revision: Int = 0
        private set

    /**
     * Optional UI hook invoked after every state change (including undo,
     * redo and erasure), so Compose can bump a draw-phase tick for external
     * mutations too. Must stay cheap and main-thread only.
     */
    var onChanged: (() -> Unit)? = null

    private val strokeList = ArrayList<Stroke>()
    val strokes: List<Stroke> get() = strokeList

    var annotations: List<Annotation> = initialAnnotations
        private set

    private var nextId = 1
    private val past = ArrayList<List<Stroke>>()
    private val future = ArrayList<List<Stroke>>()

    var selection: List<Int> = emptyList()
        private set
    var selectedRegion: AnnotationRegion? = null
        private set

    val canUndo: Boolean get() = past.isNotEmpty()
    val canRedo: Boolean get() = future.isNotEmpty()

    /** Tool captured at press; null while no gesture is active. */
    var gestureTool: Tool? = null
        private set
    val isGestureActive: Boolean get() = gestureTool != null

    private var lastView: PointD = PointD(0.0, 0.0)
    private var erasedInGesture = false
    private val removedInGesture = ArrayList<Int>()
    private val lassoViewPoints = ArrayList<PointD>()
    private var gestureSnapshot: Pair<List<Stroke>, Int>? = null

    /** Samples of the stroke currently being drawn; empty otherwise. */
    private val activeSamples = ArrayList<Sample>()

    init {
        strokeList.addAll(initialStrokes.filter { it.samples.isNotEmpty() })
        for (stroke in strokeList) nextId = maxOf(nextId, stroke.id + 1)
        refreshStaleness()
    }

    // ---------------------------------------------------------------- writing

    /**
     * Begins a gesture at a view pixel. Pen/marker start a new stroke, the
     * eraser starts a removal gesture, the lasso starts collecting the
     * selection polygon. The [eraser] flag maps a stylus eraser button or
     * eraser tip to the eraser tool regardless of the selected [tool].
     * Returns false when the gesture cannot start (already down, or the
     * press landed outside the writable page area, matching the desktop).
     */
    fun press(
        viewport: PageViewport,
        viewX: Double,
        viewY: Double,
        tool: Tool,
        brush: BrushAppearance,
        eraser: Boolean,
        timeMs: Long = 0L,
        pressure: Double? = null,
        tiltX: Double = 0.0,
        tiltY: Double = 0.0,
        buttons: Int = 0,
    ): Boolean {
        if (isGestureActive) return false
        if (!viewport.isInsidePage(viewX, viewY)) return false
        val effectiveTool = if (eraser) Tool.ERASER else tool
        gestureTool = effectiveTool
        lastView = PointD(viewX, viewY)
        erasedInGesture = false
        removedInGesture.clear()
        lassoViewPoints.clear()
        gestureSnapshot = strokeList.toList() to nextId
        when (effectiveTool) {
            Tool.PEN, Tool.MARKER -> {
                remember()
                activeSamples.clear()
                strokeList.add(Stroke(nextId++, effectiveTool, activeSamples, brush))
                // The anchor sample lands at press, mirroring `Paper::apply`.
                activeSamples.add(newSample(viewport, viewX, viewY, timeMs, pressure, tiltX, tiltY, buttons))
            }
            Tool.ERASER -> Unit
            Tool.LASSO -> {
                clearSelection()
                lassoViewPoints.add(PointD(viewX, viewY))
            }
        }
        bump()
        return true
    }

    /**
     * Continues the active gesture at a view pixel. Pen/marker append a
     * normalized sample (clamped into the page like the desktop), the eraser
     * removes whole strokes along the motion, the lasso collects points.
     */
    fun drag(
        viewport: PageViewport,
        viewX: Double,
        viewY: Double,
        timeMs: Long,
        pressure: Double?,
        tiltX: Double,
        tiltY: Double,
        buttons: Int,
    ) {
        val tool = gestureTool ?: return
        val from = lastView
        val to = PointD(viewX, viewY)
        when (tool) {
            Tool.PEN, Tool.MARKER ->
                activeSamples.add(newSample(viewport, viewX, viewY, timeMs, pressure, tiltX, tiltY, buttons))
            Tool.ERASER -> eraseBetween(viewport, from, to)
            Tool.LASSO -> lassoViewPoints.add(to)
        }
        lastView = to
        bump()
    }

    /**
     * Ends the active gesture. Returns the lasso result when the gesture was
     * a lasso, otherwise null.
     */
    fun release(viewport: PageViewport): LassoResult? {
        val tool = gestureTool ?: return null
        gestureTool = null
        var result: LassoResult? = null
        when (tool) {
            Tool.PEN, Tool.MARKER -> {
                // The release point closes the stroke, like `Paper::apply`.
                activeSamples.add(newSample(viewport, lastView.x, lastView.y, 0L, null, 0.0, 0.0, 0))
                commitActiveStroke()
            }
            Tool.ERASER -> refreshStaleness()
            Tool.LASSO -> result = finishLasso(viewport)
        }
        gestureSnapshot = null
        bump()
        return result
    }

    /**
     * Aborts an in-flight gesture. Only a partially drawn pen/marker stroke
     * is reverted (palm rejection); eraser removals already committed keep
     * their undo entry, and a cancelled lasso simply discards the polygon.
     */
    fun cancelGesture() {
        val tool = gestureTool ?: return
        gestureTool = null
        activeSamples.clear()
        when (tool) {
            Tool.PEN, Tool.MARKER -> {
                val snapshot = gestureSnapshot
                if (snapshot != null) {
                    strokeList.clear()
                    strokeList.addAll(snapshot.first)
                    nextId = snapshot.second
                }
            }
            else -> Unit
        }
        lassoViewPoints.clear()
        gestureSnapshot = null
        bump()
    }

    private fun newSample(
        viewport: PageViewport,
        viewX: Double,
        viewY: Double,
        timeMs: Long,
        pressure: Double?,
        tiltX: Double,
        tiltY: Double,
        buttons: Int,
    ): Sample {
        val page = viewport.viewToPageClamped(viewX, viewY)
        return Sample(
            x = page.x,
            y = page.y,
            timeMs = timeMs,
            pressure = pressure,
            tiltX = tiltX,
            tiltY = tiltY,
            buttons = buttons,
        )
    }

    private fun commitActiveStroke() {
        if (strokeList.isNotEmpty()) {
            val stroke = strokeList.removeAt(strokeList.size - 1)
            if (stroke.samples.isNotEmpty()) {
                strokeList.add(stroke.copy(samples = stroke.samples.toList()))
            }
        }
        activeSamples.clear()
    }

    // ------------------------------------------------------------ eraser

    /**
     * Removes every stroke whose centerline comes within half the eraser
     * width of the motion segment, scanning newest-first like the desktop.
     * The whole gesture shares one undo entry (`remember` on first removal).
     */
    private fun eraseBetween(viewport: PageViewport, from: PointD, to: PointD) {
        val halfWidth = ERASER_WIDTH_PX / 2
        for (i in strokeList.size - 1 downTo 0) {
            val stroke = strokeList[i]
            if (!strokeTouchesSegment(viewport, stroke, from, to, halfWidth)) continue
            if (!erasedInGesture) {
                remember()
                erasedInGesture = true
                clearSelection()
            }
            removedInGesture.add(stroke.id)
            strokeList.removeAt(i)
        }
        if (erasedInGesture) refreshStaleness()
    }

    private fun strokeTouchesSegment(
        viewport: PageViewport,
        stroke: Stroke,
        from: PointD,
        to: PointD,
        halfWidthPx: Double,
    ): Boolean {
        val points = strokeViewPoints(viewport, stroke)
        // Single-dot strokes extend slightly so they remain hit-testable,
        // mirroring `Paper::pathFor`.
        if (points.size == 1) {
            val p = points[0]
            return Geometry2D.segmentSegmentDistance(
                p, PointD(p.x + 0.1, p.y), from, to,
            ) <= halfWidthPx
        }
        for (i in 1 until points.size) {
            if (Geometry2D.segmentSegmentDistance(points[i - 1], points[i], from, to) <= halfWidthPx) {
                return true
            }
        }
        return false
    }

    // ------------------------------------------------------------- lasso

    /**
     * Lasso release: strokes whose outline intersects the closed polygon are
     * selected; on PDF-backed pages with no ink hit, the polygon bounding box
     * becomes a rectangle region of at least [MIN_REGION_PX] per side.
     */
    private fun finishLasso(viewport: PageViewport): LassoResult? {
        val polygon = lassoViewPoints.toList()
        lassoViewPoints.clear()
        if (polygon.isEmpty()) return null

        val selected = ArrayList<Int>()
        val edges = polygonEdges(polygon)
        for (stroke in strokeList) {
            val points = strokeViewPoints(viewport, stroke)
            if (points.any { Geometry2D.pointInPolygon(it, polygon) } ||
                strokeSegmentHitsEdges(points, edges)
            ) {
                selected.add(stroke.id)
            }
        }
        selection = selected
        selectedRegion = null
        if (selected.isEmpty() && (hasPdfBackground || sourcePdfPage >= 0)) {
            var box: RectD? = null
            for (p in polygon) box = box?.united(p) ?: RectD(p.x, p.y, 0.0, 0.0)
            val clipped = box?.intersected(viewport.inkArea)
            if (clipped != null && clipped.width >= MIN_REGION_PX && clipped.height >= MIN_REGION_PX) {
                val area = viewport.inkArea
                val region = AnnotationRegion(
                    x = (clipped.left - area.left) / area.width,
                    y = (clipped.top - area.top) / area.height,
                    width = clipped.width / area.width,
                    height = clipped.height / area.height,
                )
                if (region.isValid) {
                    selectedRegion = region
                    return LassoResult(selected, region, regionHash(region))
                }
            }
        }
        return LassoResult(selected, selectedRegion, selectedRegion?.let { regionHash(it) } ?: "")
    }

    /** Region hash for lasso uploads; empty unless the page has a PDF source. */
    fun regionHash(region: AnnotationRegion): String =
        com.inkmate.handoff.model.Annotation.regionHash(sourcePdfPage, region)

    private fun strokeSegmentHitsEdges(points: List<PointD>, edges: List<Pair<PointD, PointD>>): Boolean {
        if (points.size < 2) return false
        for (i in 1 until points.size) {
            for (edge in edges) {
                if (Geometry2D.segmentsIntersect(points[i - 1], points[i], edge.first, edge.second)) {
                    return true
                }
            }
        }
        return false
    }

    // ------------------------------------------------------- undo / redo

    fun undo() {
        if (isGestureActive || past.isEmpty()) return
        future.add(strokeList.toList())
        strokeList.clear()
        strokeList.addAll(past.removeAt(past.size - 1))
        clearSelection()
        refreshStaleness()
        bump()
    }

    fun redo() {
        if (isGestureActive || future.isEmpty()) return
        past.add(strokeList.toList())
        strokeList.clear()
        strokeList.addAll(future.removeAt(future.size - 1))
        clearSelection()
        refreshStaleness()
        bump()
    }

    private fun remember() {
        past.add(strokeList.toList())
        if (past.size > UNDO_LIMIT) past.removeAt(0)
        future.clear()
    }

    // --------------------------------------------------------- selection

    fun clearSelection() {
        selection = emptyList()
        selectedRegion = null
    }

    /** Union of the selected strokes' on-screen outlines, in view pixels. */
    fun selectionBounds(viewport: PageViewport): RectD? {
        if (selection.isNotEmpty()) {
            var bounds: RectD? = null
            for (stroke in strokeList) {
                if (stroke.id in selection) {
                    val b = strokeVisualBounds(viewport, stroke)
                    bounds = bounds?.united(b.topLeftPoint())?.united(b.bottomRightPoint()) ?: b
                }
            }
            return bounds
        }
        val region = selectedRegion
        if (region != null && region.isValid) {
            val area = viewport.inkArea
            return RectD(
                area.left + region.x * area.width,
                area.top + region.y * area.height,
                region.width * area.width,
                region.height * area.height,
            )
        }
        return null
    }

    /** In-progress lasso polygon in view pixels, for overlay drawing. */
    fun currentLasso(): List<PointD> = lassoViewPoints.toList()

    // ----------------------------------------------------------- helpers

    /**
     * Marker strokes render under pen strokes: stable sort keeping insertion
     * order inside each tool group.
     */
    fun orderedForRendering(): List<Stroke> =
        strokeList.sortedBy { if (it.tool == Tool.MARKER) 0 else 1 }

    /**
     * Stroke outline in view pixels; a single-dot stroke extends by 0.1 px
     * so it stays hit-testable, matching `Paper::pathFor`.
     */
    fun strokeViewPoints(viewport: PageViewport, stroke: Stroke): List<PointD> =
        stroke.samples.map { viewport.pageToView(it.x, it.y) }

    /**
     * On-screen bounding box of a stroke including its widest possible tip,
     * matching `Paper::visualBoundsFor` (max width / 2 + 1 px padding).
     */
    fun strokeVisualBounds(viewport: PageViewport, stroke: Stroke): RectD {
        var bounds: RectD? = null
        for (sample in stroke.samples) {
            val p = viewport.pageToView(sample.x, sample.y)
            bounds = bounds?.united(p) ?: RectD(p.x, p.y, 0.0, 0.0)
        }
        var maxWidth = stroke.brush.width
        if (stroke.brush.pressureSensitive) {
            for (sample in stroke.samples) {
                val pressure = (sample.pressure ?: DEFAULT_PRESSURE).coerceIn(0.0, 1.0)
                maxWidth = maxOf(maxWidth, stroke.brush.width * (0.35 + 1.3 * pressure))
            }
        }
        return (bounds ?: RectD(0.0, 0.0, 0.0, 0.0)).expanded(maxWidth / 2 + 1)
    }

    /**
     * Marks annotations stale when any referenced stroke is gone. Staleness
     * is monotonic: erasure never makes a valid discussion unreadable, and
     * undo never silently clears a flag already shown to the learner.
     */
    private fun refreshStaleness() {
        val inkIds = strokeList.mapTo(HashSet()) { it.id }
        annotations = annotations.map { annotation ->
            if (annotation.strokeIds.any { it !in inkIds }) {
                if (annotation.stale) annotation else annotation.copy(stale = true)
            } else {
                annotation
            }
        }
    }

    private fun bump() {
        revision++
        onChanged?.invoke()
    }

    private fun polygonEdges(polygon: List<PointD>): List<Pair<PointD, PointD>> {
        if (polygon.size < 2) return emptyList()
        val edges = ArrayList<Pair<PointD, PointD>>(polygon.size)
        for (i in polygon.indices) {
            edges.add(polygon[i] to polygon[(i + 1) % polygon.size])
        }
        return edges
    }
}

/** Outcome of a lasso gesture release. */
data class LassoResult(
    val selectedStrokeIds: List<Int>,
    val region: AnnotationRegion?,
    val regionHash: String,
)

private fun RectD.topLeftPoint() = PointD(left, top)
private fun RectD.bottomRightPoint() = PointD(right, bottom)
