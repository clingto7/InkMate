package com.inkmate.handoff.tutor

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Regression test for the worker-D integration fix: a freshly lassoed anchor
 * (never part of the attached notebook) must be able to open a margin-note
 * request through [TutorController.upsertAnnotation]. Before the fix, `request`
 * silently returned for unknown anchor ids, so the lasso-to-card flow could
 * never reach the backend.
 */
class TutorControllerUpsertTest {

    private fun stroke(id: Int): Stroke = Stroke(
        id = id,
        tool = Tool.PEN,
        samples = listOf(
            Sample(0.1, 0.2, 0, null, 0.0, 0.0, 0),
            Sample(0.3, 0.4, 1, null, 0.0, 0.0, 0),
        ),
        brush = BrushAppearance(),
    )

    @Test
    fun `upserted anchor issues a margin note request and applies the reply`() {
        val pageId = "p1"
        val anchorId = "11111111-1111-1111-1111-111111111111"
        val strokes = listOf(stroke(1))
        StubBackend().use { backend ->
            backend.handler = { request ->
                val body = JSONObject(request.body)
                StubBackend.StubResponse(
                    body = JSONObject()
                        .put("anchorId", anchorId)
                        .put("anchorHash", body.getString("anchorHash"))
                        .put("requestVersion", body.getInt("requestVersion"))
                        .put("tentativeText", "a+b")
                        .put("hint", "检查符号")
                        .put("lectureRefs", org.json.JSONArray())
                        .toString(),
                )
            }
            val controller = TutorController(
                scope = CoroutineScope(SupervisorJob() + Dispatchers.IO),
                backendProvider = { backend.baseUrl },
            )
            val created = Annotation(
                anchorId = anchorId,
                pageId = pageId,
                strokeIds = listOf(1),
                anchorHash = Annotation.geometryHash(strokes, listOf(1)),
                requestVersion = 1,
            )
            // The notebook ships with no annotations: the anchor is brand new.
            controller.attach(Notebook(id = "nb", pages = listOf(NotebookPage(id = pageId, strokes = strokes))))
            controller.upsertAnnotation(created)
            val updates = mutableListOf<Annotation>()
            controller.listener = TutorListener { update ->
                if (update is TutorUpdate.AnnotationChanged) updates.add(update.annotation)
            }
            val context = PageContext(
                currentPageId = pageId,
                pageStrokes = strokes,
            )
            controller.request(anchorId, context, question = "", initial = true)

            runBlocking {
                withTimeout(10_000) {
                    while (controller.busy(anchorId)) {
                        kotlinx.coroutines.delay(20)
                    }
                }
            }
            assertEquals(1, backend.requestsTo("/api/v1/tutor/margin-note").size)
            val sent = JSONObject(backend.requests.first().body)
            assertEquals(anchorId, sent.getString("anchorId"))
            assertEquals(1, sent.getInt("requestVersion"))
            val applied = controller.annotation(anchorId)!!
            assertEquals("检查符号", applied.hint)
            assertEquals("a+b", applied.tentativeText)
            assertEquals(false, applied.retryPending)
            assertTrue(updates.isNotEmpty())
        }
    }
}
