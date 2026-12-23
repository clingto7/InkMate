package com.inkmate.handoff.ui

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.UUID

/**
 * Unit tests for the lasso-to-annotation factory, mirroring the desktop
 * `MainWindow::selectionChanged` matching rules (stroke-id + geometry hash
 * dedupe, region hash dedupe, requestVersion = 1 on creation).
 */
class AnnotationFactoryTest {

    private val pageId = "page-1"

    private fun stroke(id: Int, vararg points: Pair<Double, Double>): Stroke = Stroke(
        id = id,
        tool = Tool.PEN,
        samples = points.map { (x, y) -> Sample(x, y, 0, null, 0.0, 0.0, 0) },
        brush = BrushAppearance(),
    )

    @Test
    fun `createForStrokes builds anchor with geometry hash and normalized region`() {
        val strokes = listOf(stroke(1, 0.1 to 0.2, 0.3 to 0.4), stroke(2, 0.15 to 0.5))
        val annotation = AnnotationFactory.createForStrokes(pageId, strokes, listOf(1, 2))!!

        assertEquals(pageId, annotation.pageId)
        assertEquals(listOf(1, 2), annotation.strokeIds)
        assertEquals(1, annotation.requestVersion)
        assertEquals(Annotation.geometryHash(strokes, listOf(1, 2)), annotation.anchorHash)
        // Union of the selected samples' bounds.
        assertEquals(0.1, annotation.region!!.x, 1e-12)
        assertEquals(0.2, annotation.region!!.y, 1e-12)
        assertEquals(0.2, annotation.region!!.width, 1e-12)
        assertEquals(0.3, annotation.region!!.height, 1e-12)
    }

    @Test
    fun `createForStrokes ignores strokes outside the selection`() {
        val strokes = listOf(stroke(1, 0.1 to 0.1, 0.2 to 0.2), stroke(9, 0.9 to 0.9))
        val annotation = AnnotationFactory.createForStrokes(pageId, strokes, listOf(1))!!
        assertEquals(0.1, annotation.region!!.x, 1e-12)
        assertEquals(0.1, annotation.region!!.width, 1e-12)
    }

    @Test
    fun `createForStrokes returns null when selected strokes are missing`() {
        val strokes = listOf(stroke(1, 0.1 to 0.1))
        assertNull(AnnotationFactory.createForStrokes(pageId, strokes, listOf(1, 404)))
        // Empty selection cannot produce a hash either.
        assertNull(AnnotationFactory.createForStrokes(pageId, strokes, emptyList()))
    }

    @Test
    fun `createForRegion keeps the given region and hash`() {
        val region = AnnotationRegion(0.2, 0.3, 0.4, 0.5)
        val hash = Annotation.regionHash(3, region)
        val annotation = AnnotationFactory.createForRegion(pageId, region, hash)!!

        assertTrue(annotation.strokeIds.isEmpty())
        assertEquals(hash, annotation.anchorHash)
        assertEquals(region, annotation.region)
        assertEquals(1, annotation.requestVersion)
    }

    @Test
    fun `createForRegion rejects invalid regions and empty hashes`() {
        assertNull(AnnotationFactory.createForRegion(pageId, AnnotationRegion(0.1, 0.1, 0.0, 0.2), "abc"))
        assertNull(
            AnnotationFactory.createForRegion(
                pageId,
                AnnotationRegion(0.1, 0.1, 0.2, 0.2),
                "",
            ),
        )
    }

    @Test
    fun `findStrokeAnchor matches only the same ids hash and page while fresh`() {
        val strokes = listOf(stroke(1, 0.1 to 0.2, 0.3 to 0.4), stroke(2, 0.2 to 0.3))
        val hash = Annotation.geometryHash(strokes, listOf(2, 1))
        val existing = Annotation(
            anchorId = UUID.randomUUID().toString(),
            pageId = pageId,
            strokeIds = listOf(1, 2),
            anchorHash = hash,
        )
        // Selection ids arrive in lasso order; matching sorts first.
        assertEquals(
            existing.anchorId,
            AnnotationFactory.findStrokeAnchor(listOf(existing), pageId, listOf(2, 1), hash)!!.anchorId,
        )
        assertNull(AnnotationFactory.findStrokeAnchor(listOf(existing), "other-page", listOf(1, 2), hash))
        assertNull(
            AnnotationFactory.findStrokeAnchor(listOf(existing), pageId, listOf(1, 2), "stale-hash"),
        )
        val stale = existing.copy(stale = true)
        assertNull(AnnotationFactory.findStrokeAnchor(listOf(stale), pageId, listOf(1, 2), hash))
    }

    @Test
    fun `findRegionAnchor matches region hash while fresh`() {
        val region = AnnotationRegion(0.1, 0.1, 0.2, 0.2)
        val hash = Annotation.regionHash(0, region)
        val existing = Annotation(
            anchorId = UUID.randomUUID().toString(),
            pageId = pageId,
            strokeIds = emptyList(),
            anchorHash = hash,
            region = region,
        )
        assertEquals(
            existing.anchorId,
            AnnotationFactory.findRegionAnchor(listOf(existing), pageId, hash)!!.anchorId,
        )
        assertNull(AnnotationFactory.findRegionAnchor(listOf(existing), pageId, "different"))
        assertNull(AnnotationFactory.findRegionAnchor(listOf(existing), pageId, ""))
        // Ink anchors never match a region hash.
        val inkAnchor = existing.copy(strokeIds = listOf(1))
        assertNull(AnnotationFactory.findRegionAnchor(listOf(inkAnchor), pageId, hash))
    }

    @Test
    fun `samplesRegion unions arbitrary samples and rejects empties`() {
        val region = AnnotationFactory.samplesRegion(
            listOf(
                Sample(0.5, 0.6, 0, null, 0.0, 0.0, 0),
                Sample(0.2, 0.1, 1, null, 0.0, 0.0, 0),
            ),
        )!!
        assertEquals(0.2, region.x, 1e-12)
        assertEquals(0.1, region.y, 1e-12)
        assertEquals(0.3, region.width, 1e-12)
        assertEquals(0.5, region.height, 1e-12)
        assertTrue(region.isValid)
        assertNull(AnnotationFactory.samplesRegion(emptyList()))
        assertFalse(AnnotationRegion(0.0, 0.0, 0.0, 0.5).isValid)
    }
}
