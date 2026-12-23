package com.inkmate.handoff.storage

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.DiscussionMessage
import com.inkmate.handoff.model.LectureRef
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import java.io.File
import java.util.UUID

// Shared fixtures for the storage tests. Values mirror the desktop parity
// fixtures in prototype/desktop/tests/{regression,notebook_v3}.cpp.

internal val TEST_ANCHOR_A = "b95ca3cd-caf0-46b9-9ad5-d23e608ec141"
internal val TEST_ANCHOR_B = "0f0e1d2c-3b4a-5968-7f6e-5d4c3b2a1908"

internal fun testStroke(id: Int, tool: Tool, vararg points: Pair<Double, Double>): Stroke = Stroke(
    id = id,
    tool = tool,
    samples = points.mapIndexed { index, (x, y) ->
        Sample(
            x = x,
            y = y,
            timeMs = (index + 1).toLong(),
            pressure = if (index == 0) 0.6 else null,
            tiltX = 3.0,
            tiltY = -2.0,
            buttons = 1,
        )
    },
    brush = if (tool == Tool.MARKER) {
        BrushAppearance(color = "#fff6c03e", width = 12.0, pressureSensitive = false)
    } else {
        BrushAppearance()
    },
)

internal fun testPage(id: String, strokes: List<Stroke> = emptyList()): NotebookPage =
    NotebookPage(id = id, strokes = strokes)

internal fun testNotebook(
    id: String,
    title: String = "独立笔记",
    pages: List<NotebookPage> = listOf(testPage("page-a")),
    annotations: List<Annotation> = emptyList(),
): Notebook = Notebook(id = id, title = title, embeddedPdf = null, pages = pages, annotations = annotations)

/** Full v3 annotation fixture carrying every persisted field. */
internal fun testAnnotation(
    anchorId: String,
    pageId: String,
    strokeIds: List<Int>,
    anchorHash: String,
    status: String = "understood",
): Annotation = Annotation(
    anchorId = anchorId,
    pageId = pageId,
    strokeIds = strokeIds,
    anchorHash = anchorHash,
    requestVersion = 4,
    status = status,
    stale = false,
    draft = "草稿",
    retryPending = true,
    retryQuestion = true,
    region = AnnotationRegion(0.1, 0.2, 0.3, 0.4),
    tentativeText = "a+b",
    correctedText = "a-b",
    hint = "检查符号",
    lectureRefs = listOf(LectureRef(0, "讲义第 1 页", "MAP 判决")),
    messages = listOf(
        DiscussionMessage("m1", "learner", "为什么？", "2026-12-12T12:00:00Z", "android"),
        DiscussionMessage("m2", "tutor", "看先验比", "2026-12-12T12:00:01.123Z", "desktop"),
    ),
)

internal fun newTempDirectory(): File =
    File(System.getProperty("java.io.tmpdir"), "inkmate-store-test-" + UUID.randomUUID())
        .apply { mkdirs() }

/**
 * Structural JSON comparison. org.json object key order is not guaranteed on
 * the JVM artifact, so serialized strings are compared by structure instead
 * of by text.
 */
internal fun assertJsonEquals(expected: Any?, actual: Any?) {
    when {
        expected is JSONObject && actual is JSONObject -> {
            assertEquals("JSON object keys differ", expected.keySet(), actual.keySet())
            for (key in expected.keySet()) {
                assertJsonEquals(expected.get(key), actual.get(key))
            }
        }
        expected is JSONArray && actual is JSONArray -> {
            assertEquals("JSON array lengths differ", expected.length(), actual.length())
            for (i in 0 until expected.length()) {
                assertJsonEquals(expected.get(i), actual.get(i))
            }
        }
        expected is Number && actual is Number ->
            assertEquals(expected.toDouble(), actual.toDouble(), 0.0)
        else -> assertEquals(expected, actual)
    }
}
