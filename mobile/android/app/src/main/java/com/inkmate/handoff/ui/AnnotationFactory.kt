package com.inkmate.handoff.ui

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.newId

/**
 * Builds margin-note anchors from lasso results, porting the desktop
 * `MainWindow::selectionChanged` flow in `prototype/desktop/main.cpp`:
 *
 * - stroke selections pick an existing non-stale annotation with the same
 *   sorted stroke ids and geometry hash instead of creating a duplicate;
 * - PDF region selections match on the region hash the same way;
 * - fresh anchors carry `requestVersion = 1` and a normalized region equal
 *   to the union of the selected strokes' page-coordinate bounds
 *   (`inkBounds` in `paper.cpp`), which later feeds the crop image upload.
 *
 * Framework-free so JVM unit tests cover the matching and hashing rules.
 */
object AnnotationFactory {

    /** Finds the non-stale annotation a stroke selection resolves to, if any. */
    fun findStrokeAnchor(
        annotations: List<Annotation>,
        pageId: String,
        strokeIds: List<Int>,
        anchorHash: String,
    ): Annotation? {
        val sorted = strokeIds.sorted()
        return annotations.firstOrNull {
            it.pageId == pageId && it.strokeIds == sorted && it.anchorHash == anchorHash && !it.stale
        }
    }

    /** Finds the non-stale annotation a PDF region selection resolves to, if any. */
    fun findRegionAnchor(
        annotations: List<Annotation>,
        pageId: String,
        regionHash: String,
    ): Annotation? {
        if (regionHash.isEmpty()) return null
        return annotations.firstOrNull {
            it.pageId == pageId && it.strokeIds.isEmpty() && it.anchorHash == regionHash && !it.stale
        }
    }

    /** Creates a fresh ink anchor for the selected strokes (`requestVersion = 1`). */
    fun createForStrokes(pageId: String, strokes: List<Stroke>, strokeIds: List<Int>): Annotation? {
        val sorted = strokeIds.sorted()
        val hash = Annotation.geometryHash(strokes, sorted)
        if (hash.isEmpty()) return null
        return Annotation(
            anchorId = newId(),
            pageId = pageId,
            strokeIds = sorted,
            anchorHash = hash,
            requestVersion = 1,
            region = unionStrokeRegion(strokes, sorted),
        )
    }

    /** Creates a fresh PDF region anchor for the lassoed rectangle. */
    fun createForRegion(pageId: String, region: AnnotationRegion, regionHash: String): Annotation? {
        if (!region.isValid || regionHash.isEmpty()) return null
        return Annotation(
            anchorId = newId(),
            pageId = pageId,
            strokeIds = emptyList(),
            anchorHash = regionHash,
            requestVersion = 1,
            region = region,
        )
    }

    /**
     * Normalized union of the selected strokes' sample bounds, mirroring the
     * desktop `inkBounds` accumulation into `Annotation.region`.
     */
    fun unionStrokeRegion(strokes: List<Stroke>, strokeIds: List<Int>): AnnotationRegion? {
        val wanted = strokeIds.toSet()
        var left = Double.MAX_VALUE
        var top = Double.MAX_VALUE
        var right = -Double.MAX_VALUE
        var bottom = -Double.MAX_VALUE
        for (stroke in strokes) {
            if (stroke.id !in wanted) continue
            for (sample in stroke.samples) {
                left = minOf(left, sample.x)
                top = minOf(top, sample.y)
                right = maxOf(right, sample.x)
                bottom = maxOf(bottom, sample.y)
            }
        }
        if (left > right || top > bottom) return null
        return AnnotationRegion(left, top, right - left, bottom - top)
    }

    /** Normalized bounds of one stroke (`inkBounds` in `paper.cpp`). */
    fun strokeRegion(stroke: Stroke): AnnotationRegion? = unionStrokeRegion(strokes = listOf(stroke), strokeIds = listOf(stroke.id))

    /** Normalized union bounds of arbitrary samples; empty input yields null. */
    fun samplesRegion(samples: List<Sample>): AnnotationRegion? {
        if (samples.isEmpty()) return null
        var left = Double.MAX_VALUE
        var top = Double.MAX_VALUE
        var right = -Double.MAX_VALUE
        var bottom = -Double.MAX_VALUE
        for (sample in samples) {
            left = minOf(left, sample.x)
            top = minOf(top, sample.y)
            right = maxOf(right, sample.x)
            bottom = maxOf(bottom, sample.y)
        }
        return AnnotationRegion(left, top, right - left, bottom - top)
    }
}
