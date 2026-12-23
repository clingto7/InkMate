package com.inkmate.handoff.tutor

import com.inkmate.handoff.model.DiscussionMessage
import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Contract tests for `TutorApi`: request bodies mirror `backend/app/schemas.py`
 * field names exactly, and responses parse into typed values including the
 * degraded flag, provider snapshots and lecture status.
 */
class TutorApiTest {

    // ------------------------------------------------------------- fixtures

    private fun marginRequest() = TutorMarginNoteRequest(
        notebookId = "nb-1",
        pageId = "p1",
        anchorId = "a-1",
        strokeIds = listOf(1, 2),
        anchorHash = "a".repeat(64),
        requestVersion = 7,
        pdfSha256 = "c".repeat(64),
        sourcePdfPage = 13,
        contextImageBase64 = "Q09OVEVYVA==",
        cropImageBase64 = "Q1JPUA==",
        ocrLines = listOf(
            OcrLine(strokeIds = listOf(1, 2), text = "y_T = 1/2", score = 0.92),
            OcrLine(strokeIds = listOf(3), text = "erfc", score = null),
        ),
        correctedText = null,
        messages = listOf(
            DiscussionMessage("m1", "learner", "为什么是加号？", "2026-12-21T09:30:00Z", "desktop")
        ),
    )

    private fun marginResponse(degraded: Boolean = false): String = JSONObject()
        .put("anchorId", "a-1")
        .put("anchorHash", "a".repeat(64))
        .put("requestVersion", 7)
        .put("tentativeText", "y_T = 1/2 + ln(P(H0)/P(H1))")
        .put("hint", "先比较先验比的对数。")
        .put(
            "lectureRefs",
            JSONArray().put(
                JSONObject().put("pageIndex", 13).put("label", "讲义第 14 页").put("snippet", "例7-1 最佳判决门限")
            ),
        )
        .put("verification", JSONObject().put("method", "sympy").put("passed", false).put("notes", "符号不一致"))
        .put("degraded", degraded)
        .toString()

    private fun discussResponse(reply: String): String = JSONObject()
        .put("anchorId", "a-1")
        .put("anchorHash", "a".repeat(64))
        .put("requestVersion", 7)
        .put("reply", reply)
        .put("lectureRefs", JSONArray())
        .put("verification", JSONObject().put("method", "vlm-only").put("passed", true).put("notes", ""))
        .put("degraded", false)
        .toString()

    private fun providersSnapshot(): String = JSONObject()
        .put("activeProvider", "glm")
        .put("fallbackOrder", JSONArray().put("deepseek"))
        .put(
            "providers",
            JSONArray().put(
                JSONObject()
                    .put("id", "glm")
                    .put("name", "GLM-4.6V")
                    .put("baseUrl", "https://open.bigmodel.cn/api/paas/v4")
                    .put("defaultBaseUrl", "https://open.bigmodel.cn/api/paas/v4")
                    .put("model", "glm-4.6v")
                    .put("defaultModel", "glm-4.6v")
                    .put("models", JSONArray().put("glm-4.6v").put("glm-4v-plus"))
                    .put("supportsVision", true)
                    .put("keyOptional", false)
                    .put("hasKey", true)
                    .put("keyHint", "sk-***")
                    .put("thinking", "on")
                    .put("extraBody", JSONObject().put("temperature", 0.2))
                    .put("keyUrl", "https://open.bigmodel.cn/keys")
                    .put("ready", true)
                    .put("missing", "")
                    .put("isActive", true)
            ),
        )
        .toString()

    private fun providerTestResponse(): String = JSONObject()
        .put("ok", true)
        .put("providerId", "glm")
        .put("model", "glm-4.6v")
        .put("latencyMs", 812)
        .put("message", "连接正常")
        .put("availableModels", JSONArray().put("glm-4.6v").put("glm-4v-plus"))
        .put("cleanedKeyChars", 3)
        .toString()

    private fun lectureStatus(): String = JSONObject()
        .put("pdfSha256", "c3e560b5")
        .put("indexed", true)
        .put("pageCount", 61)
        .put("hasKnowledgeCard", true)
        .toString()

    private fun withBackend(body: String, block: (StubBackend) -> Unit) {
        val backend = StubBackend()
        backend.handler = { StubBackend.StubResponse(body = body) }
        try {
            block(backend)
        } finally {
            backend.close()
        }
    }

    private fun JSONArray.toIntList(): List<Int> = List(length()) { getInt(it) }

    private fun JSONArray.stringList(): List<String> = List(length()) { getString(it) }

    // ---------------------------------------------------------------- tests

    @Test
    fun marginNoteRequestMirrorsBackendSchemaExactly() {
        val json = marginRequest().toJson()
        assertEquals(
            setOf(
                "notebookId", "pageId", "anchorId", "strokeIds", "anchorHash", "requestVersion",
                "correctedText", "messages", "pdfSha256", "sourcePdfPage", "ocrLines",
                "contextImageBase64", "cropImageBase64",
            ),
            json.keySet().toSet(),
        )
        assertEquals("nb-1", json.getString("notebookId"))
        assertEquals("p1", json.getString("pageId"))
        assertEquals("a-1", json.getString("anchorId"))
        assertEquals(listOf(1, 2), json.getJSONArray("strokeIds").toIntList())
        assertEquals(7, json.getInt("requestVersion"))
        assertTrue(json.isNull("correctedText"))
        assertEquals("c".repeat(64), json.getString("pdfSha256"))
        assertEquals(13, json.getInt("sourcePdfPage"))
        val line = json.getJSONArray("ocrLines").getJSONObject(0)
        assertEquals(listOf(1, 2), line.getJSONArray("strokeIds").toIntList())
        assertEquals("y_T = 1/2", line.getString("text"))
        assertEquals(0.92, line.getDouble("score"), 1e-9)
        val line2 = json.getJSONArray("ocrLines").getJSONObject(1)
        assertTrue(line2.isNull("score"))
        val message = json.getJSONArray("messages").getJSONObject(0)
        assertEquals("m1", message.getString("id"))
        assertEquals("learner", message.getString("role"))
        assertEquals("desktop", message.getString("source"))
    }

    @Test
    fun optionalRequestFieldsAreOmittedWhenAbsent() {
        val json = TutorMarginNoteRequest(
            notebookId = "nb-1",
            pageId = "p1",
            anchorId = "a-1",
            strokeIds = listOf(1),
            anchorHash = "a".repeat(64),
            requestVersion = 1,
        ).toJson()
        assertFalse(json.has("pdfSha256"))
        assertFalse(json.has("sourcePdfPage"))
        assertTrue(json.isNull("correctedText"))
        assertEquals("", json.getString("contextImageBase64"))
    }

    @Test
    fun discussRequestAddsQuestionOnTopOfMarginNotePayload() {
        val json = TutorDiscussRequest(note = marginRequest(), question = "下一步怎么做？").toJson()
        assertEquals("下一步怎么做？", json.getString("question"))
        assertEquals("a-1", json.getString("anchorId"))
        assertEquals(13, json.getInt("sourcePdfPage"))
    }

    @Test
    fun marginNoteResponseParsesTypedFieldsAndDegradedFlag() {
        withBackend(marginResponse(degraded = true)) { backend ->
            val response = runBlocking { TutorApi().marginNote(backend.baseUrl, marginRequest()) }
            assertEquals("a-1", response.anchorId)
            assertEquals("a".repeat(64), response.anchorHash)
            assertEquals(7, response.requestVersion)
            assertEquals("先比较先验比的对数。", response.hint)
            assertEquals("y_T = 1/2 + ln(P(H0)/P(H1))", response.tentativeText)
            assertEquals(13, response.lectureRefs.single().pageIndex)
            assertEquals("讲义第 14 页", response.lectureRefs.single().label)
            assertEquals("sympy", response.verification.method)
            assertFalse(response.verification.passed)
            assertTrue(response.degraded)
        }
    }

    @Test
    fun discussResponseParsesReply() {
        withBackend(discussResponse("用似然比即可。")) { backend ->
            val response = runBlocking {
                TutorApi().discuss(backend.baseUrl, TutorDiscussRequest(marginRequest(), "q"))
            }
            assertEquals("用似然比即可。", response.reply)
            assertEquals(0, response.lectureRefs.size)
            assertEquals("vlm-only", response.verification.method)
            assertTrue(!response.degraded)
        }
    }

    @Test
    fun providersSnapshotParsesProviderView() {
        withBackend(providersSnapshot()) { backend ->
            val snapshot = runBlocking { TutorApi().providersSnapshot(backend.baseUrl) }
            assertEquals("glm", snapshot.activeProvider)
            assertEquals(listOf("deepseek"), snapshot.fallbackOrder)
            val view = snapshot.providers.single()
            assertEquals("glm", view.id)
            assertEquals("GLM-4.6V", view.name)
            assertEquals("https://open.bigmodel.cn/api/paas/v4", view.baseUrl)
            assertEquals(listOf("glm-4.6v", "glm-4v-plus"), view.models)
            assertTrue(view.supportsVision)
            assertFalse(view.keyOptional)
            assertTrue(view.hasKey)
            assertEquals("sk-***", view.keyHint)
            assertEquals("on", view.thinking)
            assertEquals(0.2, view.extraBody.getDouble("temperature"), 1e-9)
            assertEquals("https://open.bigmodel.cn/keys", view.keyUrl)
            assertTrue(view.ready)
            assertEquals("", view.missing)
            assertTrue(view.isActive)
        }
    }

    @Test
    fun updateProviderSendsPutWithPathIdAndSelectiveBody() {
        withBackend(providersSnapshot()) { backend ->
            val snapshot = runBlocking {
                TutorApi().updateProvider(
                    backend.baseUrl,
                    "glm",
                    ProviderUpdateRequest(
                        baseUrl = "https://example.com/v4",
                        model = "glm-4.6v",
                        thinking = "default",
                        activate = true,
                        fallbackOrder = listOf("deepseek"),
                    ),
                )
            }
            assertEquals("glm", snapshot.activeProvider)
            val recorded = backend.requestsTo("/api/v1/providers/glm").single()
            assertEquals("PUT", recorded.method)
            val body = JSONObject(recorded.body)
            assertEquals("https://example.com/v4", body.getString("baseUrl"))
            assertEquals("glm-4.6v", body.getString("model"))
            assertEquals("default", body.getString("thinking"))
            assertTrue(body.optBoolean("activate"))
            assertEquals("deepseek", body.getJSONArray("fallbackOrder").getString(0))
            assertFalse(body.has("apiKey"))
            assertFalse(body.has("extraBody"))
        }
    }

    @Test
    fun updateProviderSendsClearKeyOnly() {
        withBackend(providersSnapshot()) { backend ->
            runBlocking {
                TutorApi().updateProvider(backend.baseUrl, "glm", ProviderUpdateRequest(clearKey = true))
            }
            val body = JSONObject(backend.requestsTo("/api/v1/providers/glm").single().body)
            assertTrue(body.optBoolean("clearKey"))
        }
    }

    @Test
    fun setActiveProviderSendsActiveAndFallback() {
        withBackend(providersSnapshot()) { backend ->
            runBlocking {
                TutorApi().setActiveProvider(backend.baseUrl, ActiveProviderRequest("glm", listOf("deepseek")))
            }
            val recorded = backend.requestsTo("/api/v1/providers/active").single()
            assertEquals("PUT", recorded.method)
            val body = JSONObject(recorded.body)
            assertEquals("glm", body.getString("activeProvider"))
            assertEquals("deepseek", body.getJSONArray("fallbackOrder").getString(0))
        }
    }

    @Test
    fun providerTestParsesResult() {
        withBackend(providerTestResponse()) { backend ->
            val response = runBlocking {
                TutorApi().testProvider(
                    backend.baseUrl,
                    ProviderTestRequest(providerId = "glm", baseUrl = "https://x", model = "glm-4.6v", thinking = "off"),
                )
            }
            assertTrue(response.ok)
            assertEquals("glm", response.providerId)
            assertEquals("glm-4.6v", response.model)
            assertEquals(812, response.latencyMs)
            assertEquals("连接正常", response.message)
            assertEquals(listOf("glm-4.6v", "glm-4v-plus"), response.availableModels)
            assertEquals(3, response.cleanedKeyChars)
            val request = backend.requestsTo("/api/v1/providers/test").single()
            assertEquals("POST", request.method)
            assertEquals("glm", JSONObject(request.body).getString("providerId"))
        }
    }

    @Test
    fun lectureStatusParsesAndIndexPostsPages() {
        withBackend(lectureStatus()) { backend ->
            val results = runBlocking {
                val api = TutorApi()
                val status = api.lectureStatus(backend.baseUrl, "c3e560b5")
                val indexed = api.indexLecture(
                    backend.baseUrl,
                    "c3e560b5",
                    LectureIndexRequest(
                        title = "通信原理 第7章",
                        pages = listOf(LecturePageInput(13, "例7-1 MAP 判决")),
                        merge = true,
                    ),
                )
                status to indexed
            }
            val (status, indexed) = results
            assertEquals("c3e560b5", status.pdfSha256)
            assertTrue(status.indexed)
            assertEquals(61, status.pageCount)
            assertTrue(status.hasKnowledgeCard)
            assertTrue(indexed.indexed)
            val recorded = backend.requestsTo("/api/v1/lectures/c3e560b5/index").single()
            assertEquals("POST", recorded.method)
            val body = JSONObject(recorded.body)
            assertEquals("通信原理 第7章", body.getString("title"))
            assertEquals(13, body.getJSONArray("pages").getJSONObject(0).getInt("pageIndex"))
            assertTrue(body.optBoolean("merge"))
        }
    }

    @Test
    fun nonSuccessResponseThrowsApiExceptionWithDetail() {
        val backend = StubBackend()
        backend.handler = { StubBackend.StubResponse(status = 422, body = "{\"detail\": \"anchorHash 不匹配\"}") }
        try {
            var thrown: Throwable? = null
            runBlocking {
                try {
                    TutorApi().marginNote(backend.baseUrl, marginRequest())
                } catch (e: Exception) {
                    thrown = e
                }
            }
            assertTrue("expected TutorApiException, got $thrown", thrown is TutorApiException)
            assertEquals(422, (thrown as TutorApiException).statusCode)
            assertTrue(thrown.message!!.contains("anchorHash 不匹配"))
        } finally {
            backend.close()
        }
    }

    @Test
    fun backendValidityRulesMatchDesktop() {
        val api = TutorApi()
        assertTrue(api.isValidBackend("http://10.0.2.2:8787"))
        assertTrue(api.isValidBackend("http://127.0.0.1:8787/"))
        assertTrue(api.isValidBackend("http://localhost:8787"))
        assertTrue(api.isValidBackend("https://backend.example.com"))
        assertFalse(api.isValidBackend("http://backend.example.com"))
        assertFalse(api.isValidBackend("ftp://10.0.2.2:8787"))
        assertFalse(api.isValidBackend("https://user:pass@example.com"))
        assertFalse(api.isValidBackend(""))
    }
}
