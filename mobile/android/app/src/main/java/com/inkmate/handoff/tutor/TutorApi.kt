package com.inkmate.handoff.tutor

import com.inkmate.handoff.model.DiscussionMessage
import com.inkmate.handoff.model.LectureRef
import com.inkmate.handoff.model.VerificationInfo
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL

/**
 * Suspend HTTP client for the tutor backend (`backend/app/main.py`), following the
 * same HttpURLConnection + kotlinx-coroutines pattern as `network/HandoffApiClient`.
 *
 * Field names mirror `backend/app/schemas.py` exactly so the desktop client and this
 * client stay interchangeable against one backend. Provider CRUD/test and lecture
 * status/index endpoints live here as well (no separate ProvidersClient); the
 * controller only consumes margin-note/discuss.
 */
class TutorApiException(
    val statusCode: Int,
    override val message: String,
) : Exception(message)

/** Default backend address for the Android emulator: 10.0.2.2 is the host loopback. */
const val DEFAULT_BACKEND_URL = "http://10.0.2.2:8787"

/** One recognized handwriting line sent as paper context. */
data class OcrLine(
    val strokeIds: List<Int> = emptyList(),
    val text: String = "",
    val score: Double? = null,
)

/**
 * Request body of `/api/v1/tutor/margin-note` (`TutorMarginNoteRequest`). `question`
 * is intentionally absent here; `/api/v1/tutor/discuss` adds it on top, mirroring the
 * backend inheritance of `TutorDiscussRequest`.
 */
data class TutorMarginNoteRequest(
    val notebookId: String,
    val pageId: String,
    val anchorId: String,
    val strokeIds: List<Int> = emptyList(),
    val anchorHash: String,
    val requestVersion: Int,
    val pdfSha256: String? = null,
    val sourcePdfPage: Int? = null,
    val contextImageBase64: String = "",
    val cropImageBase64: String = "",
    val ocrLines: List<OcrLine> = emptyList(),
    val correctedText: String? = null,
    val messages: List<DiscussionMessage> = emptyList(),
) {
    fun toJson(): JSONObject {
        val body = JSONObject()
            .put("notebookId", notebookId)
            .put("pageId", pageId)
            .put("anchorId", anchorId)
            .put("strokeIds", JSONArray().also { ids -> strokeIds.forEach { ids.put(it) } })
            .put("anchorHash", anchorHash)
            .put("requestVersion", requestVersion)
            .put("correctedText", correctedText ?: JSONObject.NULL)
            .put(
                "messages",
                JSONArray().also { array ->
                    messages.forEach { message ->
                        array.put(
                            JSONObject()
                                .put("id", message.id)
                                .put("role", message.role)
                                .put("text", message.text)
                                .put("createdAt", message.createdAt)
                                .put("source", message.source)
                        )
                    }
                },
            )
        pdfSha256?.takeIf { it.isNotEmpty() }?.let { body.put("pdfSha256", it) }
        sourcePdfPage?.takeIf { it >= 0 }?.let { body.put("sourcePdfPage", it) }
        body.put(
            "ocrLines",
            JSONArray().also { array ->
                ocrLines.forEach { line ->
                    array.put(
                        JSONObject()
                            .put("strokeIds", JSONArray().also { ids -> line.strokeIds.forEach { ids.put(it) } })
                            .put("text", line.text)
                            .put("score", line.score ?: JSONObject.NULL)
                    )
                }
            },
        )
        body.put("contextImageBase64", contextImageBase64)
        body.put("cropImageBase64", cropImageBase64)
        return body
    }
}

/** Request body of `/api/v1/tutor/discuss`: the margin-note payload plus a question. */
data class TutorDiscussRequest(
    val note: TutorMarginNoteRequest,
    val question: String,
) {
    fun toJson(): JSONObject = note.toJson().put("question", question)
}

data class TutorMarginNoteResponse(
    val anchorId: String,
    val anchorHash: String,
    val requestVersion: Int,
    val tentativeText: String,
    val hint: String,
    val lectureRefs: List<LectureRef>,
    val verification: VerificationInfo,
    val degraded: Boolean,
) {
    companion object {
        fun fromJson(o: JSONObject): TutorMarginNoteResponse = TutorMarginNoteResponse(
            anchorId = o.getString("anchorId"),
            anchorHash = o.getString("anchorHash"),
            requestVersion = o.getInt("requestVersion"),
            tentativeText = o.optString("tentativeText", ""),
            hint = o.optString("hint", ""),
            lectureRefs = parseLectureRefs(o.optJSONArray("lectureRefs")),
            verification = parseVerification(o.optJSONObject("verification")),
            degraded = o.optBoolean("degraded", false),
        )
    }
}

data class TutorDiscussResponse(
    val anchorId: String,
    val anchorHash: String,
    val requestVersion: Int,
    val reply: String,
    val lectureRefs: List<LectureRef>,
    val verification: VerificationInfo,
    val degraded: Boolean,
) {
    companion object {
        fun fromJson(o: JSONObject): TutorDiscussResponse = TutorDiscussResponse(
            anchorId = o.getString("anchorId"),
            anchorHash = o.getString("anchorHash"),
            requestVersion = o.getInt("requestVersion"),
            reply = o.optString("reply", ""),
            lectureRefs = parseLectureRefs(o.optJSONArray("lectureRefs")),
            verification = parseVerification(o.optJSONObject("verification")),
            degraded = o.optBoolean("degraded", false),
        )
    }
}

data class LecturePageInput(val pageIndex: Int, val text: String)

data class LectureIndexRequest(
    val title: String = "",
    val pages: List<LecturePageInput> = emptyList(),
    val merge: Boolean = false,
) {
    fun toJson(): JSONObject {
        val pages = JSONArray()
        this.pages.forEach { page ->
            pages.put(JSONObject().put("pageIndex", page.pageIndex).put("text", page.text))
        }
        return JSONObject().put("title", title).put("pages", pages).put("merge", merge)
    }
}

data class LectureStatusResponse(
    val pdfSha256: String,
    val indexed: Boolean,
    val pageCount: Int,
    val hasKnowledgeCard: Boolean,
) {
    companion object {
        fun fromJson(o: JSONObject): LectureStatusResponse = LectureStatusResponse(
            pdfSha256 = o.getString("pdfSha256"),
            indexed = o.optBoolean("indexed", false),
            pageCount = o.optInt("pageCount", 0),
            hasKnowledgeCard = o.optBoolean("hasKnowledgeCard", false),
        )
    }
}

data class ProviderView(
    val id: String,
    val name: String,
    val baseUrl: String,
    val defaultBaseUrl: String,
    val model: String,
    val defaultModel: String,
    val models: List<String>,
    val supportsVision: Boolean,
    val keyOptional: Boolean,
    val hasKey: Boolean,
    val keyHint: String,
    val thinking: String,
    val extraBody: JSONObject,
    val keyUrl: String,
    val ready: Boolean,
    val missing: String,
    val isActive: Boolean,
) {
    companion object {
        fun fromJson(o: JSONObject): ProviderView = ProviderView(
            id = o.getString("id"),
            name = o.optString("name", ""),
            baseUrl = o.optString("baseUrl", ""),
            defaultBaseUrl = o.optString("defaultBaseUrl", ""),
            model = o.optString("model", ""),
            defaultModel = o.optString("defaultModel", ""),
            models = o.optJSONArray("models").toStringList(),
            supportsVision = o.optBoolean("supportsVision", true),
            keyOptional = o.optBoolean("keyOptional", false),
            hasKey = o.optBoolean("hasKey", false),
            keyHint = o.optString("keyHint", ""),
            thinking = o.optString("thinking", "off"),
            extraBody = o.optJSONObject("extraBody") ?: JSONObject(),
            keyUrl = o.optString("keyUrl", ""),
            ready = o.optBoolean("ready", false),
            missing = o.optString("missing", ""),
            isActive = o.optBoolean("isActive", false),
        )
    }
}

data class ProvidersSnapshot(
    val activeProvider: String,
    val fallbackOrder: List<String>,
    val providers: List<ProviderView>,
) {
    companion object {
        fun fromJson(o: JSONObject): ProvidersSnapshot = ProvidersSnapshot(
            activeProvider = o.optString("activeProvider", ""),
            fallbackOrder = o.optJSONArray("fallbackOrder").toStringList(),
            providers = buildList {
                o.optJSONArray("providers")?.let { array ->
                    for (i in 0 until array.length()) add(ProviderView.fromJson(array.getJSONObject(i)))
                }
            },
        )
    }
}

/** Mirrors `ProviderUpdateRequest`; null/absent fields are omitted from the payload. */
data class ProviderUpdateRequest(
    val baseUrl: String? = null,
    val model: String? = null,
    val apiKey: String? = null,
    val clearKey: Boolean = false,
    val thinking: String? = null,
    val extraBody: JSONObject? = null,
    val activate: Boolean = false,
    val fallbackOrder: List<String>? = null,
) {
    fun toJson(): JSONObject {
        val body = JSONObject()
        baseUrl?.let { body.put("baseUrl", it) }
        model?.let { body.put("model", it) }
        apiKey?.takeIf { it.isNotBlank() }?.let { body.put("apiKey", it) }
        if (clearKey) body.put("clearKey", true)
        thinking?.let { body.put("thinking", it) }
        extraBody?.let { body.put("extraBody", it) }
        body.put("activate", activate)
        fallbackOrder?.let { body.put("fallbackOrder", JSONArray().also { array -> it.forEach { array.put(it) } }) }
        return body
    }
}

data class ActiveProviderRequest(
    val activeProvider: String,
    val fallbackOrder: List<String>? = null,
) {
    fun toJson(): JSONObject {
        val body = JSONObject().put("activeProvider", activeProvider)
        fallbackOrder?.let { body.put("fallbackOrder", JSONArray().also { array -> it.forEach { array.put(it) } }) }
        return body
    }
}

data class ProviderTestRequest(
    val providerId: String,
    val baseUrl: String? = null,
    val model: String? = null,
    val apiKey: String? = null,
    val thinking: String? = null,
) {
    fun toJson(): JSONObject {
        val body = JSONObject().put("providerId", providerId)
        baseUrl?.let { body.put("baseUrl", it) }
        model?.let { body.put("model", it) }
        apiKey?.takeIf { it.isNotBlank() }?.let { body.put("apiKey", it) }
        thinking?.let { body.put("thinking", it) }
        return body
    }
}

data class ProviderTestResponse(
    val ok: Boolean,
    val providerId: String,
    val model: String,
    val latencyMs: Int,
    val message: String,
    val availableModels: List<String>,
    val cleanedKeyChars: Int,
) {
    companion object {
        fun fromJson(o: JSONObject): ProviderTestResponse = ProviderTestResponse(
            ok = o.optBoolean("ok", false),
            providerId = o.optString("providerId", ""),
            model = o.optString("model", ""),
            latencyMs = o.optInt("latencyMs", 0),
            message = o.optString("message", ""),
            availableModels = o.optJSONArray("availableModels").toStringList(),
            cleanedKeyChars = o.optInt("cleanedKeyChars", 0),
        )
    }
}

class TutorApi {

    suspend fun marginNote(baseUrl: String, request: TutorMarginNoteRequest): TutorMarginNoteResponse =
        withContext(Dispatchers.IO) {
            val body = exchange("POST", tutorUrl(baseUrl, "/api/v1/tutor/margin-note"), request.toJson().toString())
            TutorMarginNoteResponse.fromJson(JSONObject(body))
        }

    suspend fun discuss(baseUrl: String, request: TutorDiscussRequest): TutorDiscussResponse =
        withContext(Dispatchers.IO) {
            val body = exchange("POST", tutorUrl(baseUrl, "/api/v1/tutor/discuss"), request.toJson().toString())
            TutorDiscussResponse.fromJson(JSONObject(body))
        }

    suspend fun providersSnapshot(baseUrl: String): ProvidersSnapshot = withContext(Dispatchers.IO) {
        ProvidersSnapshot.fromJson(JSONObject(exchange("GET", tutorUrl(baseUrl, "/api/v1/providers"), payload = null)))
    }

    suspend fun updateProvider(baseUrl: String, providerId: String, request: ProviderUpdateRequest): ProvidersSnapshot =
        withContext(Dispatchers.IO) {
            val body = exchange("PUT", tutorUrl(baseUrl, "/api/v1/providers/$providerId"), request.toJson().toString())
            ProvidersSnapshot.fromJson(JSONObject(body))
        }

    suspend fun setActiveProvider(baseUrl: String, request: ActiveProviderRequest): ProvidersSnapshot =
        withContext(Dispatchers.IO) {
            val body = exchange("PUT", tutorUrl(baseUrl, "/api/v1/providers/active"), request.toJson().toString())
            ProvidersSnapshot.fromJson(JSONObject(body))
        }

    suspend fun testProvider(baseUrl: String, request: ProviderTestRequest): ProviderTestResponse =
        withContext(Dispatchers.IO) {
            val body = exchange("POST", tutorUrl(baseUrl, "/api/v1/providers/test"), request.toJson().toString())
            ProviderTestResponse.fromJson(JSONObject(body))
        }

    suspend fun lectureStatus(baseUrl: String, pdfSha256: String): LectureStatusResponse =
        withContext(Dispatchers.IO) {
            LectureStatusResponse.fromJson(
                JSONObject(exchange("GET", tutorUrl(baseUrl, "/api/v1/lectures/$pdfSha256"), payload = null))
            )
        }

    suspend fun indexLecture(baseUrl: String, pdfSha256: String, request: LectureIndexRequest): LectureStatusResponse =
        withContext(Dispatchers.IO) {
            LectureStatusResponse.fromJson(
                JSONObject(
                    exchange("POST", tutorUrl(baseUrl, "/api/v1/lectures/$pdfSha256/index"), request.toJson().toString())
                )
            )
        }

    /** Mirrors the desktop validity rule: HTTPS anywhere, plain HTTP only for local dev hosts. */
    fun isValidBackend(address: String): Boolean {
        val trimmed = address.trim()
        if (trimmed.isEmpty()) return false
        return try {
            val url = URL(trimmed)
            val host = url.host
            if (host.isEmpty() || url.userInfo != null || url.query != null || url.ref != null) return false
            val local = host == "localhost" || host == "10.0.2.2" ||
                host.startsWith("127.") || host == "::1" || host == "[::1]"
            url.protocol == "https" || (local && url.protocol == "http")
        } catch (_: Exception) {
            false
        }
    }

    private fun tutorUrl(baseUrl: String, route: String): String =
        baseUrl.trim().trimEnd('/') + route

    /**
     * Blocking request executor; callers wrap it in `Dispatchers.IO`. The 45 s read
     * timeout matches the desktop `QNetworkRequest::setTransferTimeout(45000)`.
     */
    private fun exchange(method: String, targetUrl: String, payload: String?): String {
        val conn = (URL(targetUrl).openConnection() as HttpURLConnection).apply {
            requestMethod = method
            connectTimeout = 10_000
            readTimeout = 45_000
            setRequestProperty("Accept", "application/json")
            if (payload != null) {
                doOutput = true
                setRequestProperty("Content-Type", "application/json; charset=utf-8")
            }
        }
        try {
            if (payload != null) {
                OutputStreamWriter(conn.outputStream, Charsets.UTF_8).use { writer ->
                    writer.write(payload)
                    writer.flush()
                }
            }
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream)
            val text = BufferedReader(InputStreamReader(stream, Charsets.UTF_8)).use { it.readText() }
            if (code !in 200..299) {
                throw TutorApiException(code, errorMessage(code, text))
            }
            return text
        } finally {
            conn.disconnect()
        }
    }

    private fun errorMessage(statusCode: Int, body: String): String {
        val detail = try {
            JSONObject(body).opt("detail")?.toString()
        } catch (_: Exception) {
            null
        }
        val base = "后端请求失败 ($statusCode)"
        return if (detail.isNullOrBlank()) base else "$base：${detail.take(200)}"
    }
}

private fun JSONArray?.toStringList(): List<String> = buildList {
    if (this@toStringList == null) return@buildList
    for (i in 0 until length()) add(getString(i))
}

private fun parseLectureRefs(array: JSONArray?): List<LectureRef> = buildList {
    if (array == null) return@buildList
    for (i in 0 until array.length()) {
        val ref = array.getJSONObject(i)
        add(
            LectureRef(
                pageIndex = ref.getInt("pageIndex"),
                label = ref.getString("label"),
                snippet = ref.optString("snippet", ""),
            )
        )
    }
}

private fun parseVerification(o: JSONObject?): VerificationInfo =
    if (o == null) {
        VerificationInfo()
    } else {
        VerificationInfo(
            method = o.optString("method", "vlm-only"),
            passed = o.optBoolean("passed", true),
            notes = o.optString("notes", ""),
        )
    }
