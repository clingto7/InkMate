package com.inkmate.handoff.canvas

import kotlin.math.hypot

/**
 * Pure page-viewport math for the handwriting canvas, ported from the desktop
 * prototype: the letterboxed writable area is `Paper::inkArea` (page
 * millimeters scaled into the view with KeepAspectRatio and centered), the
 * normalized mapping is `Paper::toWidget`, and the zoom limits mirror
 * `ViewTransform::set` (0.25 .. 4.0). Pan and zoom are Android additions for
 * the single-screen client; at zoom 1 with zero pan the result is identical
 * to the desktop widget.
 *
 * Framework-free (no android.* or compose imports) so JVM unit tests cover it.
 */

data class PointD(val x: Double, val y: Double)

data class RectD(val left: Double, val top: Double, val width: Double, val height: Double) {
    val right: Double get() = left + width
    val bottom: Double get() = top + height
    val isEmpty: Boolean get() = width <= 0.0 || height <= 0.0

    fun contains(x: Double, y: Double): Boolean =
        x >= left && x <= right && y >= top && y <= bottom

    fun united(point: PointD): RectD {
        val l = minOf(left, point.x)
        val t = minOf(top, point.y)
        return RectD(l, t, maxOf(right, point.x) - l, maxOf(bottom, point.y) - t)
    }

    fun expanded(by: Double): RectD =
        RectD(left - by, top - by, width + 2 * by, height + 2 * by)

    fun intersected(other: RectD): RectD? {
        val l = maxOf(left, other.left)
        val t = maxOf(top, other.top)
        val r = minOf(right, other.right)
        val b = minOf(bottom, other.bottom)
        if (r <= l || b <= t) return null
        return RectD(l, t, r - l, b - t)
    }
}

data class PageViewport(
    val viewWidth: Double,
    val viewHeight: Double,
    val pageWidthMm: Double,
    val pageHeightMm: Double,
    val zoom: Double = DEFAULT_ZOOM,
    val panX: Double = 0.0,
    val panY: Double = 0.0,
) {
    companion object {
        /** Matches `ViewTransform` on the desktop. */
        const val MIN_ZOOM = 0.25
        const val MAX_ZOOM = 4.0
        const val DEFAULT_ZOOM = 1.0
    }

    /** Pixels per millimeter when the page exactly fits the view (zoom 1). */
    val fitScale: Double
        get() = if (viewWidth <= 0 || viewHeight <= 0 || pageWidthMm <= 0 || pageHeightMm <= 0) {
            0.0
        } else {
            minOf(viewWidth / pageWidthMm, viewHeight / pageHeightMm)
        }

    /** The letterboxed, writable page area in view pixels (`Paper::inkArea`). */
    val inkArea: RectD
        get() {
            val w = pageWidthMm * fitScale * zoom
            val h = pageHeightMm * fitScale * zoom
            return RectD((viewWidth - w) / 2 + panX, (viewHeight - h) / 2 + panY, w, h)
        }

    /** Normalized page point -> view pixel (`Paper::toWidget`). */
    fun pageToView(x: Double, y: Double): PointD {
        val area = inkArea
        return PointD(area.left + x * area.width, area.top + y * area.height)
    }

    /** View pixel -> normalized page point, clamped into the writable area. */
    fun viewToPageClamped(x: Double, y: Double): PointD {
        val area = inkArea
        val nx = if (area.width > 0) (x - area.left) / area.width else 0.0
        val ny = if (area.height > 0) (y - area.top) / area.height else 0.0
        return PointD(nx.coerceIn(0.0, 1.0), ny.coerceIn(0.0, 1.0))
    }

    /** True when a view pixel lies on the writable page area (`inkArea().contains`). */
    fun isInsidePage(x: Double, y: Double): Boolean = inkArea.contains(x, y)

    /**
     * Multiplies the zoom by [factor], clamped to the desktop limits, while
     * keeping the page point currently under the view pixel [focus] fixed.
     */
    fun zoomBy(factor: Double, focus: PointD): PageViewport {
        val nextZoom = (zoom * factor).coerceIn(MIN_ZOOM, MAX_ZOOM)
        if (zoom == nextZoom) return this
        val area = inkArea
        val anchorX = if (area.width > 0) (focus.x - area.left) / area.width else 0.5
        val anchorY = if (area.height > 0) (focus.y - area.top) / area.height else 0.5
        val nextW = pageWidthMm * fitScale * nextZoom
        val nextH = pageHeightMm * fitScale * nextZoom
        // Solve pan so that inkOrigin' + anchor * size' lands on the focus.
        return copy(
            zoom = nextZoom,
            panX = focus.x - (viewWidth - nextW) / 2 - anchorX * nextW,
            panY = focus.y - (viewHeight - nextH) / 2 - anchorY * nextH,
        )
    }

    fun panBy(dx: Double, dy: Double): PageViewport = copy(panX = panX + dx, panY = panY + dy)

    /** Fit the whole page into the view: zoom 1, no pan (the desktop default). */
    fun fitPage(): PageViewport = copy(zoom = DEFAULT_ZOOM, panX = 0.0, panY = 0.0)
}

/** Segment/point geometry helpers shared by the eraser and lasso hit tests. */
internal object Geometry2D {

    fun pointSegmentDistance(p: PointD, a: PointD, b: PointD): Double {
        val abx = b.x - a.x
        val aby = b.y - a.y
        val lengthSquared = abx * abx + aby * aby
        if (lengthSquared == 0.0) return hypot(p.x - a.x, p.y - a.y)
        val t = ((p.x - a.x) * abx + (p.y - a.y) * aby) / lengthSquared
        val clamped = t.coerceIn(0.0, 1.0)
        val cx = a.x + clamped * abx
        val cy = a.y + clamped * aby
        return hypot(p.x - cx, p.y - cy)
    }

    fun segmentSegmentDistance(a1: PointD, a2: PointD, b1: PointD, b2: PointD): Double {
        if (segmentsIntersect(a1, a2, b1, b2)) return 0.0
        return minOf(
            pointSegmentDistance(a1, b1, b2),
            pointSegmentDistance(a2, b1, b2),
            pointSegmentDistance(b1, a1, a2),
            pointSegmentDistance(b2, a1, a2),
        )
    }

    fun segmentsIntersect(p1: PointD, p2: PointD, q1: PointD, q2: PointD): Boolean {
        val d1 = cross(q1, q2, p1)
        val d2 = cross(q1, q2, p2)
        val d3 = cross(p1, p2, q1)
        val d4 = cross(p1, p2, q2)
        if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) {
            return true
        }
        if (d1 == 0.0 && onSegment(q1, q2, p1)) return true
        if (d2 == 0.0 && onSegment(q1, q2, p2)) return true
        if (d3 == 0.0 && onSegment(p1, p2, q1)) return true
        if (d4 == 0.0 && onSegment(p1, p2, q2)) return true
        return false
    }

    /** Even-odd ray casting; [polygon] may be open (closed implicitly). */
    fun pointInPolygon(p: PointD, polygon: List<PointD>): Boolean {
        if (polygon.size < 3) return false
        var inside = false
        var j = polygon.size - 1
        for (i in polygon.indices) {
            val a = polygon[i]
            val b = polygon[j]
            if ((a.y > p.y) != (b.y > p.y)) {
                val intersectX = (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x
                if (p.x < intersectX) inside = !inside
            }
            j = i
        }
        return inside
    }

    private fun cross(a: PointD, b: PointD, p: PointD): Double =
        (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)

    private fun onSegment(a: PointD, b: PointD, p: PointD): Boolean =
        p.x >= minOf(a.x, b.x) && p.x <= maxOf(a.x, b.x) &&
            p.y >= minOf(a.y, b.y) && p.y <= maxOf(a.y, b.y)
}
