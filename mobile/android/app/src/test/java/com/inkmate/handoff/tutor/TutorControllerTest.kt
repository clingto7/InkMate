package com.inkmate.handoff.tutor

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * Desktop-parity tests for the per-anchor request scheduler: late-reply discard,
 * supersede semantics, stale-on-erase, offline draft retention with explicit retry,
 * degraded-response surfacing and the timeout path.
 */
class TutorControllerTest {

    private val pageId = "p1"
    private val anchorId = "11111111-1111-1111-1111-111111111111"

    // ---------------------------------------------------------------- fixtures

    private fun stroke(id: Int): Stroke = Stroke(
        id = id,
        tool = Tool.PEN,
        samples = listOf(
            Sample(0.1, 0.2, 0, null, 0.0, 0.0, 0),
            Sample(0.3, 0.4, 1, null, 0.0, 0.0, 0),
        ),
        brush = BrushAppearance(),
    )

    private data class Fixture(val notebook: Notebook, val strokes: List<Stroke>, val annotation: Annotation)

    private fun fixture(): Fixture {
        val strokes = listOf(stroke(1), stroke(2))
        val hash = Annotation.geometryHash(strokes, listOf(1, 2))
        val annotation = Annotation(
            anchorId = anchorId,
            pageId = pageId,
            strokeIds = listOf(1, 2),
            anchorHash = hash,
            requestVersion = 1,
        )
        val notebook = Notebook(
            id = "nb-1",
            pages = listOf(NotebookPage(id = pageId, strokes = strokes)),
            annotations = listOf(annotation),
        )
        return Fixture(notebook, strokes, annotation)
    }

    private fun context(strokes: List<Stroke>, ocrPageId: String = "", ocrStatus: String = "current") = PageContext(
        currentPageId = pageId,
        pageStrokes = strokes,
        sourcePdfPage = -1,
        ocrPageId = ocrPageId,
        ocrStatus = ocrStatus,
        ocrLines = listOf(OcrLine(strokeIds = listOf(1, 2), text = "y_T", score = 0.9)),
    )

    private fun marginReply(annotation: Annotation, version: Int, hint: String, degraded: Boolean = false): String =
        JSONObject()
            .put("anchorId", annotation.anchorId)
            .put("anchorHash", annotation.anchorHash)
            .put("requestVersion", version)
            .put("tentativeText", "y_T = 1/2 + ln(P(H0)/P(H1))")
            .put("hint", hint)
            .put(
                "lectureRefs",
                JSONArray().put(JSONObject().put("pageIndex", 13).put("label", "讲义第 14 页").put("snippet", "例7-1")),
            )
            .put("verification", JSONObject().put("method", "sympy").put("passed", true).put("notes", "ok"))
            .put("degraded", degraded)
            .toString()

    private fun discussReply(annotation: Annotation, version: Int, reply: String): String = JSONObject()
        .put("anchorId", annotation.anchorId)
        .put("anchorHash", annotation.anchorHash)
        .put("requestVersion", version)
        .put("reply", reply)
        .put("lectureRefs", JSONArray())
        .put("verification", JSONObject().put("method", "vlm-only").put("passed", true).put("notes", ""))
        .put("degraded", false)
        .toString()

    private class Harness(
        val controller: TutorController,
        val updates: MutableList<TutorUpdate>,
        val backend: StubBackend,
        val fixture: Fixture,
    ) {
        val anchorId: String get() = fixture.annotation.anchorId
    }

    /** A controller pointed at [backend]; the refused-port default exercises the offline path. */
    private fun harness(
        backend: StubBackend,
        backendUrl: () -> String = { backend.baseUrl },
        timeoutMs: Long = 5_000,
        fixture: Fixture = fixture(),
    ): Harness {
        val updates = synchronizedListOf<TutorUpdate>()
        val controller = TutorController(
            api = TutorApi(),
            scope = CoroutineScope(SupervisorJob() + Dispatchers.IO),
            backendProvider = backendUrl,
            timeoutMs = timeoutMs,
        )
        controller.listener = TutorListener { updates.add(it) }
        controller.attach(fixture.notebook)
        return Harness(controller, updates, backend, fixture)
    }

    private fun await(timeoutMs: Long = 5_000, condition: () -> Boolean) {
        val deadline = System.currentTimeMillis() + timeoutMs
        while (!condition() && System.currentTimeMillis() < deadline) Thread.sleep(10)
        assertTrue("condition not met within ${timeoutMs}ms", condition())
    }

    /** Handler that echoes each margin-note request's own version back. */
    private fun echoingMarginHandler(annotation: Annotation, hint: String = "提示"): (StubBackend.RecordedRequest) -> StubBackend.StubResponse =
        { request ->
            val version = JSONObject(request.body).getInt("requestVersion")
            StubBackend.StubResponse(body = marginReply(annotation, version, hint))
        }

    // ------------------------------------------------------------------ tests

    @Test
    fun lateReplyForSupersededVersionIsDiscarded() {
        val fix = fixture()
        val firstReceived = CountDownLatch(1)
        val releaseFirst = CountDownLatch(1)
        val backend = StubBackend()
        var marginCalls = 0
        backend.handler = { request ->
            if (request.path == "/api/v1/tutor/margin-note" && marginCalls++ == 0) {
                firstReceived.countDown()
                releaseFirst.await(5, TimeUnit.SECONDS)
                StubBackend.StubResponse(body = marginReply(fix.annotation, version = 2, hint = "迟到的旧提示"))
            } else {
                StubBackend.StubResponse(body = marginReply(fix.annotation, version = 3, hint = "纠错后的新提示"))
            }
        }
        backend.use {
            val h = harness(backend)
            h.controller.request(h.anchorId, context(fix.strokes))
            assertTrue(firstReceived.await(5, TimeUnit.SECONDS))
            // A corrected-text re-request supersedes the in-flight version.
            h.controller.request(h.anchorId, context(fix.strokes))
            await { backend.requestsTo("/api/v1/tutor/margin-note").size == 2 }
            releaseFirst.countDown()

            await { h.controller.annotation(h.anchorId)?.hint == "纠错后的新提示" }
            val anchor = h.controller.annotation(h.anchorId)!!
            assertEquals(3, anchor.requestVersion)
            assertFalse(anchor.retryPending)
            assertFalse(anchor.retryQuestion)
            assertTrue(anchor.tentativeText.startsWith("y_T"))
            assertEquals(13, anchor.lectureRefs.single().pageIndex)
            // The late reply must never have replaced the applied one.
            h.updates.filterIsInstance<TutorUpdate.AnnotationChanged>().forEach {
                assertTrue(it.annotation.hint != "迟到的旧提示")
            }
        }
    }

    @Test
    fun staleOnEraseMarksImmediatelyAndInFlightReplyKeepsFlag() {
        val fix = fixture()
        val release = CountDownLatch(1)
        val received = CountDownLatch(1)
        val backend = StubBackend()
        backend.handler = { request ->
            if (request.path == "/api/v1/tutor/margin-note") {
                received.countDown()
                release.await(5, TimeUnit.SECONDS)
                StubBackend.StubResponse(body = marginReply(fix.annotation, version = 2, hint = "基于旧笔迹的提示"))
            } else {
                StubBackend.StubResponse(status = 404, body = "{}")
            }
        }
        backend.use {
            val h = harness(backend)
            h.controller.request(h.anchorId, context(fix.strokes))
            assertTrue(received.await(5, TimeUnit.SECONDS))
            // Erase both strokes while the reply is in flight: stale is immediate.
            h.controller.markInkChanged(pageId, emptyList())
            assertTrue(h.controller.annotation(h.anchorId)!!.stale)

            release.countDown()
            await { !h.controller.annotation(h.anchorId)!!.retryPending }
            val anchor = h.controller.annotation(h.anchorId)!!
            // The reply is still applied (old-ink annotation), stale flag preserved.
            assertEquals("基于旧笔迹的提示", anchor.hint)
            assertTrue(anchor.stale)
            assertFalse(anchor.retryPending)
        }
    }

    @Test
    fun requestOnChangedInkMarksStaleWithoutSending() {
        val fix = fixture()
        val backend = StubBackend()
        backend.use {
            val h = harness(backend)
            h.controller.markInkChanged(pageId, listOf(stroke(1)))
            h.controller.request(h.anchorId, context(listOf(stroke(1))))
            val anchor = h.controller.annotation(h.anchorId)!!
            assertTrue(anchor.stale)
            assertEquals(1, anchor.requestVersion)
            Thread.sleep(150)
            assertTrue(backend.requests.isEmpty())
        }
    }

    @Test
    fun pdfRegionAnchorsSurviveInkChanges() {
        val fix = fixture()
        val regionAnchor = fix.annotation.copy(
            anchorId = "22222222-2222-2222-2222-222222222222",
            strokeIds = emptyList(),
            region = AnnotationRegion(0.1, 0.1, 0.3, 0.3),
        )
        val notebook = fix.notebook.copy(annotations = listOf(regionAnchor))
        val backend = StubBackend()
        backend.use {
            val h = harness(backend, fixture = Fixture(notebook, fix.strokes, regionAnchor))
            h.controller.markInkChanged(pageId, emptyList())
            assertFalse(h.controller.annotation(regionAnchor.anchorId)!!.stale)
        }
    }

    @Test
    fun offlineFailureRetainsDraftAndExplicitRetryAppliesDiscuss() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = { request ->
            if (request.path == "/api/v1/tutor/discuss") {
                val version = JSONObject(request.body).getInt("requestVersion")
                StubBackend.StubResponse(body = discussReply(fix.annotation, version, reply = "比较先验比的对数即可。"))
            } else {
                StubBackend.StubResponse(status = 404, body = "{}")
            }
        }
        var backendUrl = "http://127.0.0.1:9" // refused port: offline
        backend.use {
            val h = harness(backend, backendUrl = { backendUrl }, fixture = fix)
            val question = "为什么用似然比判决？"
            h.controller.request(h.anchorId, context(fix.strokes), question = question)
            await { !h.controller.busy(h.anchorId) }

            val failed = h.controller.annotation(h.anchorId)!!
            assertEquals(question, failed.draft)
            assertTrue(failed.retryPending)
            assertTrue(failed.retryQuestion)
            assertTrue(failed.messages.isEmpty())
            assertTrue(h.updates.any { it is TutorUpdate.RequestFailed && it.anchorId == h.anchorId })

            // Reconnect and retry explicitly from the retained draft.
            backendUrl = it.baseUrl
            h.controller.retry(h.anchorId, context(fix.strokes))
            await { h.controller.annotation(h.anchorId)!!.messages.size == 2 }

            val anchor = h.controller.annotation(h.anchorId)!!
            assertEquals("learner", anchor.messages[0].role)
            assertEquals(question, anchor.messages[0].text)
            assertEquals("android", anchor.messages[0].source)
            assertEquals("tutor", anchor.messages[1].role)
            assertEquals("比较先验比的对数即可。", anchor.messages[1].text)
            assertEquals("android", anchor.messages[1].source)
            assertEquals("", anchor.draft)
            assertFalse(anchor.retryPending)
            assertFalse(anchor.retryQuestion)
            assertEquals(3, anchor.requestVersion)
            val discussBody = JSONObject(backend.requestsTo("/api/v1/tutor/discuss").single().body)
            assertEquals(question, discussBody.getString("question"))
            assertEquals(3, discussBody.getInt("requestVersion"))
        }
    }

    @Test
    fun marginNoteRetryReusesDraftWithoutQuestion() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = { request ->
            if (request.path == "/api/v1/tutor/margin-note") {
                echoingMarginHandler(fix.annotation, "重试后的提示")(request)
            } else {
                StubBackend.StubResponse(status = 404, body = "{}")
            }
        }
        var backendUrl = "http://127.0.0.1:9"
        backend.use {
            val h = harness(backend, backendUrl = { backendUrl }, fixture = fix)
            h.controller.request(h.anchorId, context(fix.strokes))
            await { !h.controller.busy(h.anchorId) }
            val failed = h.controller.annotation(h.anchorId)!!
            assertTrue(failed.retryPending)
            assertFalse(failed.retryQuestion)

            backendUrl = it.baseUrl
            h.controller.retry(h.anchorId, context(fix.strokes))
            await { h.controller.annotation(h.anchorId)!!.hint == "重试后的提示" }
            assertFalse(h.controller.annotation(h.anchorId)!!.retryPending)
            assertEquals("", h.controller.annotation(h.anchorId)!!.draft)
        }
    }

    @Test
    fun timeoutFailsIntoRetainedDraft() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = {
            StubBackend.StubResponse(delayMs = 1_000, body = marginReply(fix.annotation, version = 2, hint = "太迟"))
        }
        backend.use {
            val h = harness(backend, timeoutMs = 200, fixture = fix)
            h.controller.request(h.anchorId, context(fix.strokes), question = "超时问题")
            await { !h.controller.busy(h.anchorId) }
            val anchor = h.controller.annotation(h.anchorId)!!
            assertEquals("超时问题", anchor.draft)
            assertTrue(anchor.retryPending)
            assertTrue(anchor.retryQuestion)
            assertEquals("", anchor.hint)
            assertTrue(h.updates.any { it is TutorUpdate.RequestFailed && "超时" in it.message })
        }
    }

    @Test
    fun degradedFlagIsSurfacedToListenerAndReplyApplied() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = { request ->
            StubBackend.StubResponse(
                body = marginReply(fix.annotation, version = 2, hint = "降级提示", degraded = true)
            )
        }
        backend.use {
            val h = harness(backend)
            h.controller.request(h.anchorId, context(fix.strokes))
            await { h.updates.any { it is TutorUpdate.AnchorStatus && it.degraded } }
            val status = h.updates.filterIsInstance<TutorUpdate.AnchorStatus>().single()
            assertTrue(status.degraded)
            assertEquals(h.anchorId, status.anchorId)
            assertEquals("降级提示", h.controller.annotation(h.anchorId)!!.hint)
            assertFalse(h.controller.annotation(h.anchorId)!!.retryPending)
        }
    }

    @Test
    fun ocrLinesOnlyTravelForCurrentInPageRecognition() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = { request ->
            echoingMarginHandler(fix.annotation)(request)
        }
        backend.use {
            val h = harness(backend)
            // Wrong page: lines dropped.
            h.controller.request(h.anchorId, context(fix.strokes, ocrPageId = "other-page"), initial = true)
            await { backend.requestsTo("/api/v1/tutor/margin-note").size == 1 }
            // Pending recognition: lines dropped.
            h.controller.request(h.anchorId, context(fix.strokes, ocrPageId = pageId, ocrStatus = "pending"))
            await { backend.requestsTo("/api/v1/tutor/margin-note").size == 2 }
            // Current page and current status: lines included.
            h.controller.request(h.anchorId, context(fix.strokes, ocrPageId = pageId, ocrStatus = "current"))
            await { backend.requestsTo("/api/v1/tutor/margin-note").size == 3 }
            await { !h.controller.busy(h.anchorId) }

            val bodies = backend.requestsTo("/api/v1/tutor/margin-note").map { JSONObject(it.body) }
            assertEquals(0, bodies[0].getJSONArray("ocrLines").length())
            assertEquals(0, bodies[1].getJSONArray("ocrLines").length())
            val line = bodies[2].getJSONArray("ocrLines").getJSONObject(0)
            assertEquals("y_T", line.getString("text"))
            assertEquals(0.9, line.getDouble("score"), 1e-9)
            assertEquals(2, line.getJSONArray("strokeIds").length())
            assertEquals(3, h.controller.annotation(h.anchorId)!!.requestVersion)
            assertEquals("提示", h.controller.annotation(h.anchorId)!!.hint)
        }
    }

    @Test
    fun initialRequestKeepsStoredVersionAndAttachesNotebookContext() {
        val fix = fixture()
        val backend = StubBackend()
        backend.handler = { request ->
            StubBackend.StubResponse(body = marginReply(fix.annotation, version = 1, hint = "首次提示"))
        }
        backend.use {
            val h = harness(backend)
            val ctx = context(fix.strokes).copy(sourcePdfPage = 13)
            h.controller.request(h.anchorId, ctx, initial = true)
            await { !h.controller.busy(h.anchorId) }
            val body = JSONObject(backend.requestsTo("/api/v1/tutor/margin-note").single().body)
            assertEquals(1, body.getInt("requestVersion"))
            assertEquals("nb-1", body.getString("notebookId"))
            assertEquals("p1", body.getString("pageId"))
            assertEquals(fix.annotation.anchorHash, body.getString("anchorHash"))
            assertFalse(body.has("pdfSha256"))
            assertEquals(2, body.getJSONArray("strokeIds").length())
            assertEquals(JSONObject.NULL, body.opt("correctedText"))
            assertTrue(body.has("messages"))
            assertEquals("首次提示", h.controller.annotation(h.anchorId)!!.hint)
        }
    }

    @Test
    fun requestOutsideCurrentPageIsIgnored() {
        val fix = fixture()
        val backend = StubBackend()
        backend.use {
            val h = harness(backend)
            h.controller.request(h.anchorId, context(fix.strokes).copy(currentPageId = "p2"))
            Thread.sleep(150)
            assertTrue(backend.requests.isEmpty())
            assertFalse(h.controller.annotation(h.anchorId)!!.retryPending)
        }
    }

    @Test
    fun replyToAnchorDrawnAfterAttachIsNotFlaggedStale() {
        val fix = fixture()
        // Fresh notebook: the attach-time page snapshot carries no strokes, mirroring
        // a workspace install where the user draws on the canvas afterwards.
        val freshNotebook = fix.notebook.copy(pages = listOf(NotebookPage(id = pageId)))
        val anchor = fix.annotation
        val backend = StubBackend()
        backend.handler = { StubBackend.StubResponse(body = marginReply(anchor, version = 1, hint = "新笔迹提示")) }
        backend.use {
            val h = harness(backend, fixture = Fixture(freshNotebook, fix.strokes, anchor))
            // The user draws, the workspace reports the live ink, then lasso creates
            // the anchor and fires the initial request.
            h.controller.markInkChanged(pageId, fix.strokes)
            h.controller.upsertAnnotation(anchor)
            h.controller.request(anchor.anchorId, context(fix.strokes), question = "", initial = true)
            await { backend.requestsTo("/api/v1/tutor/margin-note").size == 1 }
            await { h.controller.annotation(anchor.anchorId)?.hint == "新笔迹提示" }
            val applied = h.controller.annotation(anchor.anchorId)!!
            assertFalse("live-ink truth must not flag a fresh anchor stale", applied.stale)
            assertFalse(applied.retryPending)
        }
    }
}
